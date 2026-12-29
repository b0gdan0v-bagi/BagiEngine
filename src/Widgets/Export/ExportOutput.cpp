#include "ExportOutput.h"

#include <BECore/Config/XmlDocument.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/Export/ExportSigningKey.h>

namespace BECore {

    namespace {

        /// What a config takes of an overlay; the rest stays its own
        constexpr StringView kRendererAttributes[] = {"renderer", "fallbackRenderer"};
        constexpr StringView kPartialSuffix = ".partial";
        constexpr StringView kPreviousSuffix = ".previous";
        /// Of one tool: `ditto` and `codesign` take as long as the project is large, far past the default, and a cancel does not wait for it
        constexpr uint32_t kToolTimeoutMs = 30 * 60 * 1000;

        Path Sibling(const Path& folder, StringView suffix) {
            return Path(Format("{}{}", folder.View(), suffix));
        }

        /// Whether @p candidate or a folder above it, as written, is @p target
        bool IsBelow(Path candidate, const Path& target) {
            while (!candidate.Empty()) {
                if (candidate == target || IsSameFile(candidate.View(), target.View()).value_or(false)) {
                    return true;
                }
                const Path parent = candidate.Parent();
                if (parent == candidate) {
                    return false;
                }
                candidate = parent;
            }
            return false;
        }

        /// A folder the export may delete: missing, empty, or a package (it has the marker)
        ExportOutcome CheckReplaceable(const Path& folder) {
            if (IsSymbolicLink(folder.View())) {
                return std::unexpected(Format("'{}' is a link: choose a folder", folder.View()));
            }
            const auto info = GetFileInfo(folder);
            if (!info) {
                return {};
            }
            if (info->kind != FileKind::Directory) {
                return std::unexpected(Format("'{}' exists and is not a folder", folder.View()));
            }
            if (IsFileAt(folder / PackageLayout::kMarkerFile)) {
                return {};
            }
            const auto empty = IsEmptyDirectory(folder.View());
            if (!empty) {
                return std::unexpected(empty.error());
            }
            if (!*empty) {
                return std::unexpected(Format("'{}' is not empty and is no package (no {}): choose an empty or a new folder", folder.View(), PackageLayout::kMarkerFile));
            }
            return {};
        }

    }  // namespace

    bool IsFileAt(const Path& path) {
        const auto info = GetFileInfo(path);
        return info && info->kind == FileKind::File;
    }

    Path WithoutTrailingSeparator(const Path& path) {
        StringView text = path.View();
        while (text.size() > 1 && PathIsSeparator(text.back())) {
            text.remove_suffix(1);
        }
        return Path(text);
    }

    Path CanonicalOr(const Path& path) {
        auto canonical = WeaklyCanonicalPath(path.View());
        return canonical ? Path(eastl::move(*canonical)) : path;
    }

    bool IsExportWithin(const Path& path, const Path& folder) {
        const Path target = CanonicalOr(folder);
        // As written finds a link that lies in the folder, resolved one that leads into it from outside
        return IsBelow(path, target) || IsBelow(CanonicalOr(path), target);
    }

    std::expected<Path, String> ResolveExportOutput(const Path& requested, const Path& defaultFolder, const Path& project, const PackagedContentRoots& roots, const Path& bundle,
                                                    const Path& keyFolder) {
        Path raw = requested.Empty() ? defaultFolder : requested;
        if (!raw.IsAbsolute()) {
            const auto current = CurrentDirectory();
            if (!current) {
                return std::unexpected(current.error());
            }
            raw = Path(*current) / raw;
        }
        raw = WithoutTrailingSeparator(raw);
        // Asked before the links are resolved, which would hide the one this is
        if (IsSymbolicLink(raw.View())) {
            return std::unexpected(Format("'{}' is a link: choose a folder", raw.View()));
        }
        const auto canonical = WeaklyCanonicalPath(raw.View());
        if (!canonical) {
            return std::unexpected(canonical.error());
        }
        const Path output(*canonical);

        const Path* contentRoots[] = {&project, &roots.engine, &roots.app, &roots.platform};
        for (const Path* root : contentRoots) {
            // A package without a platform folder: an empty path would mean the working folder
            if (root->Empty()) {
                continue;
            }
            if (IsExportWithin(CanonicalOr(*root), output)) {
                return std::unexpected(Format("'{}' is or contains '{}': choose a folder of its own", output.View(), root->View()));
            }
            for (const StringView mount : kExportContentMounts) {
                if (IsExportWithin(output, *root / mount)) {
                    return std::unexpected(Format("'{}' is inside the content folder '{}'", output.View(), (*root / mount).View()));
                }
            }
        }
        if (IsExportWithin(output, bundle)) {
            return std::unexpected(Format("'{}' is inside the editor itself ('{}')", output.View(), bundle.View()));
        }
        const Path keys = keyFolder.Empty() ? GetExportKeyFolder() : keyFolder;
        for (const Path& folder : {output, Sibling(output, kPartialSuffix), Sibling(output, kPreviousSuffix)}) {
            if (!keys.Empty() && IsExportWithin(keys, folder)) {
                return std::unexpected(
                    Format("the signing key cannot lie in the output folder: {} is inside {}, which the export removes ({} names it)", keys.View(), folder.View(), kExportKeyDirVariable));
            }
            if (auto replaceable = CheckReplaceable(folder); !replaceable) {
                return std::unexpected(replaceable.error());
            }
        }
        return output;
    }

    bool IsExportShaderSource(StringView path) {
        return eastl::find(eastl::begin(kExportShaderSources), eastl::end(kExportShaderSources), PathExtension(path)) != eastl::end(kExportShaderSources);
    }

    std::unexpected<String> UnreadableExportContent(const Path& file) {
        return std::unexpected(Format("'{}' cannot be read: is it a link that leads nowhere?", file.View()));
    }

    String EscapeMarkup(StringView text) {
        String escaped;
        for (const char byte : text) {
            if (byte == '&') {
                escaped += "&amp;";
            } else if (byte == '<') {
                escaped += "&lt;";
            } else if (byte == '>') {
                escaped += "&gt;";
            } else {
                escaped.push_back(byte);
            }
        }
        return escaped;
    }

    std::expected<String, String> RewritePlayConfig(const Path& source, const Path& overlay) {
        XmlDocument document;
        if (!document.LoadFromFile(source)) {
            return std::unexpected(Format("'{}' cannot be read as XML", source.View()));
        }
        pugi::xml_node root = document.GetRoot().GetPugiNode();
        if (StringView(root.name()) != "root") {
            return std::unexpected(Format("'{}' has no <root> element", source.View()));
        }
        XmlDocument settings;
        if (!settings.LoadFromFile(overlay)) {
            return std::unexpected(Format("the package has no readable '{}'", overlay.View()));
        }
        const auto set = [&root](StringView name, StringView value) {
            pugi::xml_attribute attribute = FindXmlAttribute(root, name);
            if (!attribute) {
                attribute = root.append_attribute(String(name.data(), name.size()).c_str());
            }
            attribute.set_value(value.data(), value.size());
        };
        for (const StringView name : kRendererAttributes) {
            const Optional<StringView> value = settings.GetRoot().GetAttribute(name);
            if (!value) {
                return std::unexpected(Format("'{}' names no {}", overlay.View(), name));
            }
            set(name, *value);
        }
        set("mode", "Play");
        return document.ToText();
    }

    ExportRun::ExportRun(const Path& output, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel)
        : _output(output), _log(log), _runTool(runTool), _cancel(cancel), _partial(Sibling(output, kPartialSuffix)) {}

    void ExportRun::Write(StringView text) {
        // Nothing can be told about a log that cannot be written
        (void)_log.Write(text);
        (void)_log.Flush();
    }

    void ExportRun::Say(StringView line) {
        Write(line);
        Write("\n");
    }

    void ExportRun::Step(int number, StringView name) {
        Say(Format("== step {}/{}: {}", number, kStepCount, name));
    }

    ExportOutcome ExportRun::Checkpoint() const {
        if (_cancel.load()) {
            return std::unexpected(String("cancelled"));
        }
        return {};
    }

    std::expected<int, String> ExportRun::Tool(Span<const StringView> argv) {
        String command("$");
        for (const StringView argument : argv) {
            command += argument.find(' ') == StringView::npos ? Format(" {}", argument) : Format(" \"{}\"", argument);
        }
        Say(command);
        const auto result = _runTool(argv, ToolRunLimits{.timeoutMs = kToolTimeoutMs, .cancel = &_cancel});
        if (!result) {
            Say(result.error());
            return std::unexpected(result.error());
        }
        for (const String* output : {&result->standardOutput, &result->standardError}) {
            Write(*output);
            if (!output->empty() && output->back() != '\n') {
                Write("\n");
            }
        }
        return result->exitCode;
    }

    ExportOutcome ExportRun::RequireTool(Span<const StringView> argv) {
        if (auto checked = Checkpoint(); !checked) {
            return checked;
        }
        const auto code = Tool(argv);
        if (!code) {
            return std::unexpected(code.error());
        }
        if (*code != 0) {
            return std::unexpected(Format("{} failed with exit code {}", argv.front(), *code));
        }
        return {};
    }

    ExportOutcome ExportRun::Copy(const Path& from, const Path& to) {
        if (auto checked = Checkpoint(); !checked) {
            return checked;
        }
        return CopyFileTo(from.View(), to.View());
    }

    ExportOutcome ExportRun::WriteText(const Path& file, StringView text) {
        if (auto made = CreateDirectories(file.Parent().View()); !made) {
            return made;
        }
        return WriteFileAtomically(file.View(), text, WriteDurability::Flushed);
    }

    ExportOutcome ExportRun::OpenPartial(StringView marker) {
        if (auto checked = Checkpoint(); !checked) {
            return checked;
        }
        if (auto replaceable = CheckReplaceable(_partial); !replaceable) {
            return replaceable;
        }
        if (GetFileInfo(_partial)) {
            if (auto removed = RemoveTree(_partial.View()); !removed) {
                return removed;
            }
        }
        _ownsPartial = true;
        // First: it makes what a killed export leaves behind replaceable
        return WriteText(_partial / PackageLayout::kMarkerFile, marker);
    }

    ExportOutcome ExportRun::ReplaceOutput() {
        if (auto checked = Checkpoint(); !checked) {
            return checked;
        }
        const Path previous = Sibling(_output, kPreviousSuffix);
        // Asked again: the export took a while, and a person may have put files there
        for (const Path* folder : {&_output, &previous}) {
            if (auto replaceable = CheckReplaceable(*folder); !replaceable) {
                return replaceable;
            }
        }
        if (GetFileInfo(previous)) {
            if (auto removed = RemoveTree(previous.View()); !removed) {
                return removed;
            }
        }
        const bool hadOutput = GetFileInfo(_output).has_value();
        if (hadOutput) {
            if (auto moved = RenameFile(_output.View(), previous.View()); !moved) {
                return moved;
            }
        }
        if (auto moved = RenameFile(_partial.View(), _output.View()); !moved) {
            if (hadOutput) {
                if (const auto back = RenameFile(previous.View(), _output.View()); !back) {
                    Say(Format("warning: the old package stays in {}: {}", previous.View(), back.error()));
                }
            }
            return moved;
        }
        // The new package is in place: a file of the old one that cannot be removed does not fail the export
        if (hadOutput) {
            if (const auto removed = RemoveTree(previous.View()); !removed) {
                Say(Format("warning: {}", removed.error()));
            }
        }
        return {};
    }

    int ExportRun::Finish(const ExportOutcome& made) {
        if (_ownsPartial && GetFileInfo(_partial)) {
            if (const auto removed = RemoveTree(_partial.View()); !removed) {
                Say(Format("warning: {}", removed.error()));
            }
        }
        if (made) {
            Say(Format("== export ok: {}", _output.View()));
            return 0;
        }
        if (_cancel.load()) {
            Say("== export cancelled");
            return kExportExitCancelled;
        }
        String reason = made.error();
        eastl::replace(reason.begin(), reason.end(), '\n', ' ');
        Say(Format("== export failed: {}", reason));
        return 1;
    }

}  // namespace BECore
