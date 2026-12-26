#include "ExportApp.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Utils/EngineVersion.h>
#include <EASTL/sort.h>
#include <Widgets/Export/ExportLaunch.h>

namespace BECore {

    namespace {

        /// `package_app.MINIMUM_SYSTEM`
        constexpr StringView kMinimumSystem = "26.0";
        constexpr StringView kNoticesFile = "THIRD_PARTY_NOTICES.txt";
        constexpr StringView kIconName = "AppIcon";
        constexpr StringView kIconFile = "AppIcon.icns";
        /// The folder of a project that holds its own icon
        constexpr StringView kProjectMacFolder = "macos";
        constexpr StringView kApplicationConfig = "config/ApplicationConfig.xml";
        constexpr StringView kContentMounts[] = {"config", "assets"};
        /// What the app takes of the package's platform file; the rest is the project's or the engine's
        constexpr StringView kRendererAttributes[] = {"renderer", "fallbackRenderer"};
        constexpr StringView kPartialSuffix = ".partial";
        constexpr StringView kPreviousSuffix = ".previous";

        constexpr StringView kChmod = "/bin/chmod";
        constexpr StringView kCodesign = "/usr/bin/codesign";
        constexpr StringView kDitto = "/usr/bin/ditto";
        constexpr StringView kOpen = "/usr/bin/open";

        /// The program of the editor's package that can export
        constexpr StringView kPlayerProgram = "BagiPlayer";

        constexpr int kStepCount = 3;
        /// Of one tool: `ditto` and `codesign` take as long as the project is large, far past the default, and a cancel does not wait for it
        constexpr uint32_t kToolTimeoutMs = 30 * 60 * 1000;

        using Outcome = std::expected<void, String>;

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

        Path Sibling(const Path& folder, StringView suffix) {
            return Path(Format("{}{}", folder.View(), suffix));
        }

        Path CanonicalOr(const Path& path) {
            auto canonical = WeaklyCanonicalPath(path.View());
            return canonical ? Path(eastl::move(*canonical)) : path;
        }

        /// Whether @p path is @p folder or lies below it, also under another spelling of it (a link, another letter case)
        bool IsWithin(const Path& path, const Path& folder) {
            const Path target = CanonicalOr(folder);
            Path candidate = path;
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
        Outcome CheckReplaceable(const Path& folder) {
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

        std::expected<Path, String> ResolveOutput(const Path& requested, const ExportProject& project, const PackagedContentRoots& roots, const Path& bundle) {
            Path raw = requested.Empty() ? project.folder / "dist" / Format("{}-app", project.name) : requested;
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

            const Path* contentRoots[] = {&project.folder, &roots.engine, &roots.app, &roots.platform};
            for (const Path* root : contentRoots) {
                // A package without a platform folder: an empty path would mean the working folder
                if (root->Empty()) {
                    continue;
                }
                if (IsWithin(CanonicalOr(*root), output)) {
                    return std::unexpected(Format("'{}' is or contains '{}': choose a folder of its own", output.View(), root->View()));
                }
                for (const StringView mount : kContentMounts) {
                    if (IsWithin(output, *root / mount)) {
                        return std::unexpected(Format("'{}' is inside the content folder '{}'", output.View(), (*root / mount).View()));
                    }
                }
            }
            if (IsWithin(output, bundle)) {
                return std::unexpected(Format("'{}' is inside the editor itself ('{}')", output.View(), bundle.View()));
            }
            for (const Path& folder : {output, Sibling(output, kPartialSuffix), Sibling(output, kPreviousSuffix)}) {
                if (auto replaceable = CheckReplaceable(folder); !replaceable) {
                    return std::unexpected(replaceable.error());
                }
            }
            return output;
        }

        /// The application config the app reads, the project's or else the engine's, with the package's renderers and `mode="Play"`
        std::expected<String, String> PlayApplicationConfig(const Path& project, const PackagedContentRoots& roots) {
            Path source = project / kApplicationConfig;
            if (!IsFileAt(source)) {
                source = roots.engine / kApplicationConfig;
            }
            XmlDocument document;
            if (!document.LoadFromFile(source)) {
                return std::unexpected(Format("'{}' cannot be read as XML", source.View()));
            }
            pugi::xml_node root = document.GetRoot().GetPugiNode();
            if (StringView(root.name()) != "root") {
                return std::unexpected(Format("'{}' has no <root> element", source.View()));
            }
            const Path overlayFile = roots.platform / kApplicationConfig;
            XmlDocument overlay;
            if (roots.platform.Empty() || !overlay.LoadFromFile(overlayFile)) {
                return std::unexpected(Format("the package has no readable platform/{}", kApplicationConfig));
            }
            const auto set = [&root](StringView name, StringView value) {
                pugi::xml_attribute attribute = FindXmlAttribute(root, name);
                if (!attribute) {
                    attribute = root.append_attribute(String(name.data(), name.size()).c_str());
                }
                attribute.set_value(value.data(), value.size());
            };
            for (const StringView name : kRendererAttributes) {
                const Optional<StringView> value = overlay.GetRoot().GetAttribute(name);
                if (!value) {
                    return std::unexpected(Format("'{}' names no {}", overlayFile.View(), name));
                }
                set(name, *value);
            }
            set("mode", "Play");
            return document.ToText();
        }

        String EscapedXmlText(StringView text) {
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

        /// The keys of `package_app.info_plist` for an app. CFBundleVersion is 1: a friend's Mac has no `git` to count commits with
        String InfoPlist(const ExportProject& project) {
            const String name = EscapedXmlText(StringView(project.name.data(), project.name.size()));
            String plist = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                           "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                           "<plist version=\"1.0\">\n<dict>\n";
            const auto add = [&plist](StringView key, StringView escapedValue) { plist += Format("  <key>{}</key>\n  <string>{}</string>\n", key, escapedValue); };
            add("CFBundleDevelopmentRegion", "en");
            add("CFBundleDisplayName", name);
            add("CFBundleExecutable", name);
            add("CFBundleIconFile", kIconName);
            add("CFBundleIdentifier", ExportBundleId(project.name));
            add("CFBundleInfoDictionaryVersion", "6.0");
            add("CFBundleName", name);
            add("CFBundlePackageType", "APPL");
            add("CFBundleShortVersionString", kEngineVersion);
            add("CFBundleVersion", "1");
            add("LSMinimumSystemVersion", kMinimumSystem);
            for (const ExportUsageText& usage : project.usage) {
                add(usage.key, EscapedXmlText(StringView(usage.text.data(), usage.text.size())));
            }
            plist += "  <key>NSHighResolutionCapable</key>\n  <true/>\n</dict>\n</plist>\n";
            return plist;
        }

        std::expected<Vector<String>, String> ListLibraries(const Path& binaries, StringView program) {
            Vector<String> libraries;
            const auto listed = WalkDirectory(binaries.View(), WalkMode::Folder, [&libraries, program](StringView name, FileKind kind) {
                if (kind == FileKind::File && name != program && !name.starts_with(".")) {
                    libraries.emplace_back(name.data(), name.size());
                }
                return true;
            });
            if (!listed) {
                return std::unexpected(listed.error());
            }
            eastl::sort(libraries.begin(), libraries.end());
            return libraries;
        }

        /// One run of a plan: what it says goes to the log, and its partial folder is its own to remove
        class AppExport {
        public:
            AppExport(const ExportAppPlan& plan, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel)
                : _plan(plan), _log(log), _runTool(runTool), _cancel(cancel), _partial(Sibling(plan.output, kPartialSuffix)) {}

            int Run() {
                const Outcome made = Make();
                if (_ownsPartial && GetFileInfo(_partial)) {
                    if (const auto removed = RemoveTree(_partial.View()); !removed) {
                        Say(Format("warning: {}", removed.error()));
                    }
                }
                if (made) {
                    Say(Format("== export ok: {}", _plan.output.View()));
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

        private:
            void Write(StringView text) {
                // Nothing can be told about a log that cannot be written
                (void)_log.Write(text);
                (void)_log.Flush();
            }

            void Say(StringView line) {
                Write(line);
                Write("\n");
            }

            /// An error once the export was cancelled, which ends it at the next file or tool
            Outcome Checkpoint() const {
                if (_cancel.load()) {
                    return std::unexpected(String("cancelled"));
                }
                return {};
            }

            void Step(int number, StringView name) {
                Say(Format("== step {}/{}: {}", number, kStepCount, name));
            }

            /// The tool's exit code; an error for a tool that cannot run
            std::expected<int, String> Tool(Span<const StringView> argv) {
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

            Outcome RequireTool(Span<const StringView> argv) {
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

            Outcome Copy(const Path& from, const Path& to) {
                if (auto checked = Checkpoint(); !checked) {
                    return checked;
                }
                return CopyFileTo(from.View(), to.View());
            }

            /// The content folder @p from as a package takes it, into @p to
            Outcome CopyContent(const Path& from, const Path& to) {
                if (auto made = CreateDirectories(to.View()); !made) {
                    return made;
                }
                return WalkExportContent(from, [this, &from, &to](const Path& relative, FileKind kind) -> Outcome {
                    if (kind == FileKind::Directory) {
                        return CreateDirectories((to / relative).View());
                    }
                    if (kind != FileKind::File) {
                        return std::unexpected(Format("'{}' cannot be read: is it a link that leads nowhere?", (from / relative).View()));
                    }
                    return Copy(from / relative, to / relative);
                });
            }

            Outcome WriteText(const Path& file, StringView text) {
                if (auto made = CreateDirectories(file.Parent().View()); !made) {
                    return made;
                }
                return WriteFileAtomically(file.View(), text, WriteDurability::Flushed);
            }

            Outcome Assemble(const Path& app) {
                const Path contents = app / "Contents";
                const Path binaries = contents / "MacOS";
                const Path resources = contents / "Resources";
                const Path content = resources / PackageLayout::kContentFolder;
                const Path appContent = content / PackageLayout::kAppFolder;
                for (const Path& folder : {binaries, appContent}) {
                    if (auto made = CreateDirectories(folder.View()); !made) {
                        return made;
                    }
                }
                if (auto copied = CopyContent(_plan.engineContent, content / PackageLayout::kEngineFolder); !copied) {
                    return copied;
                }
                for (const StringView mount : kContentMounts) {
                    if (const Path from = _plan.project.folder / mount; IsDirectory(from.View())) {
                        if (auto copied = CopyContent(from, appContent / mount); !copied) {
                            return copied;
                        }
                    }
                }
                if (auto copied = Copy(_plan.project.folder / kProjectManifestFile, appContent / kProjectManifestFile); !copied) {
                    return copied;
                }
                if (auto written = WriteText(content / PackageLayout::kPlatformFolder / kApplicationConfig, _plan.applicationConfig); !written) {
                    return written;
                }
                const String marker = Format("{}\n{}\n", _plan.project.name, PackageLayout::kBundleLine);
                if (auto written = WriteText(resources / PackageLayout::kMarkerFile, marker); !written) {
                    return written;
                }
                if (auto copied = Copy(_plan.notices, resources / kNoticesFile); !copied) {
                    return copied;
                }
                if (auto copied = Copy(_plan.icon, resources / kIconFile); !copied) {
                    return copied;
                }
                // Copied by the engine, byte by byte: a tool that copies files would take the editor's quarantine attribute along
                for (const String& library : _plan.libraries) {
                    if (auto copied = Copy(_plan.binaries / library, binaries / library); !copied) {
                        return copied;
                    }
                }
                if (auto copied = Copy(_plan.binaries / _plan.program, binaries / _plan.project.name); !copied) {
                    return copied;
                }
                return WriteText(contents / "Info.plist", _plan.infoPlist);
            }

            /// The folders the engine makes are closed to other users and its copies are not executable
            Outcome SetModes(const Path& app) {
                const StringView readable[] = {kChmod, "-R", "a+rX", _partial.View()};
                if (auto done = RequireTool(readable); !done) {
                    return done;
                }
                Vector<Path> binaries;
                for (const String& library : _plan.libraries) {
                    binaries.push_back(app / "Contents" / "MacOS" / library);
                }
                binaries.push_back(app / "Contents" / "MacOS" / _plan.project.name);
                Vector<StringView> argv{kChmod, "a+x"};
                for (const Path& binary : binaries) {
                    argv.push_back(binary.View());
                }
                return RequireTool({argv.data(), argv.size()});
            }

            /// Ad hoc: the libraries, then the bundle, whose signature seals its resources. An app that cannot be signed still runs on this Mac
            Outcome Sign(const Path& app) {
                Vector<Path> targets;
                for (const String& library : _plan.libraries) {
                    targets.push_back(app / "Contents" / "MacOS" / library);
                }
                targets.push_back(app);
                for (const Path& target : targets) {
                    if (auto checked = Checkpoint(); !checked) {
                        return checked;
                    }
                    const StringView argv[] = {kCodesign, "--force", "--sign", "-", "--timestamp=none", target.View()};
                    const auto code = Tool(argv);
                    if (!code || *code != 0) {
                        // A cancel ends the tool too, and that is no app that cannot be signed
                        if (auto cancelled = Checkpoint(); !cancelled) {
                            return cancelled;
                        }
                        Say(Format("warning: cannot sign {}: the app is not signed and runs on this Mac only", target.View()));
                        return {};
                    }
                }
                const StringView verify[] = {kCodesign, "--verify", "--deep", "--strict", app.View()};
                return RequireTool(verify);
            }

            Outcome Replace() {
                const Path previous = Sibling(_plan.output, kPreviousSuffix);
                // Asked again: the export took a while, and a person may have put files there
                for (const Path* folder : {&_plan.output, &previous}) {
                    if (auto replaceable = CheckReplaceable(*folder); !replaceable) {
                        return replaceable;
                    }
                }
                if (GetFileInfo(previous)) {
                    if (auto removed = RemoveTree(previous.View()); !removed) {
                        return removed;
                    }
                }
                const bool hadOutput = GetFileInfo(_plan.output).has_value();
                if (hadOutput) {
                    if (auto moved = RenameFile(_plan.output.View(), previous.View()); !moved) {
                        return moved;
                    }
                }
                if (auto moved = RenameFile(_partial.View(), _plan.output.View()); !moved) {
                    if (hadOutput) {
                        if (const auto back = RenameFile(previous.View(), _plan.output.View()); !back) {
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

            Outcome Make() {
                const String bundle = Format("{}.app", _plan.project.name);
                const Path app = _partial / bundle;

                Step(1, "copy");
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
                if (auto written = WriteText(_partial / PackageLayout::kMarkerFile, Format("{}/Contents/MacOS/{}\n", bundle, _plan.project.name)); !written) {
                    return written;
                }
                if (auto assembled = Assemble(app); !assembled) {
                    return assembled;
                }
                if (auto modes = SetModes(app); !modes) {
                    return modes;
                }

                Step(2, "sign");
                if (auto signedApp = Sign(app); !signedApp) {
                    return signedApp;
                }

                Step(3, "zip");
                // ditto, not a zip library: it keeps the executable bits and the signature
                const Path archive = _partial / Format("{}-macos-arm64.zip", _plan.project.name);
                const StringView zip[] = {kDitto, "-c", "-k", "--keepParent", app.View(), archive.View()};
                if (auto zipped = RequireTool(zip); !zipped) {
                    return zipped;
                }
                if (auto checked = Checkpoint(); !checked) {
                    return checked;
                }
                return Replace();
            }

            const ExportAppPlan& _plan;
            File& _log;
            ExportToolRunner _runTool;
            const std::atomic<bool>& _cancel;
            Path _partial;
            bool _ownsPartial = false;
        };

    }  // namespace

    Optional<Path> FindExportPackage(const Path& executableDirectory) {
        const Path resources = WithoutTrailingSeparator(executableDirectory);
        const Optional<PackagedContentRoots> roots = FindPackagedContentRoots(resources);
        if (!roots || !roots->editor || StringView(roots->program) != kPlayerProgram || !IsFileAt(resources.Parent() / "MacOS" / kPlayerProgram)) {
            return {};
        }
        return resources;
    }

    const Optional<Path>& GetExportPackage() {
        static const Optional<Path> package = FindExportPackage(ExecutableDirectory());
        return package;
    }

    std::expected<Vector<String>, String> BuildExportedAppRunLaunch(StringView folder) {
        const Path output(folder);
        // The first line of the folder's marker is the program inside the bundle
        const Optional<PackagedContentRoots> marker = FindPackagedContentRoots(output);
        const StringView program = marker ? StringView(marker->program) : StringView();
        const size_t bundleEnd = program.find('/');
        if (bundleEnd == StringView::npos) {
            return std::unexpected(Format("'{}' holds no exported app", folder));
        }
        const Path app = output / program.substr(0, bundleEnd);
        return Vector<String>{String(kOpen.data(), kOpen.size()), String("-n"), String(app.View())};
    }

    std::expected<ExportAppPlan, String> PlanExportApp(const ExportAppRequest& request) {
        auto project = ReadExportProject(request.project);
        if (!project) {
            return std::unexpected(project.error());
        }
        const Path resources = CanonicalOr(WithoutTrailingSeparator(request.package));
        const Optional<PackagedContentRoots> roots = FindPackagedContentRoots(resources);
        if (!roots || !roots->editor) {
            return std::unexpected(Format("'{}' is no package of the editor", resources.View()));
        }
        const Path contents = resources.Parent();

        ExportAppPlan plan;
        plan.project = eastl::move(*project);
        plan.engineContent = roots->engine;
        plan.binaries = contents / "MacOS";
        plan.program = roots->program;
        plan.notices = resources / kNoticesFile;
        plan.icon = plan.project.folder / kProjectMacFolder / kIconFile;
        if (!IsFileAt(plan.icon)) {
            plan.icon = resources / kIconFile;
        }
        if (plan.program.empty() || !IsFileAt(plan.binaries / plan.program)) {
            return std::unexpected(Format("the package has no program '{}' in '{}'", plan.program, plan.binaries.View()));
        }
        for (const Path* file : {&plan.notices, &plan.icon}) {
            if (!IsFileAt(*file)) {
                return std::unexpected(Format("the package has no '{}'", file->View()));
            }
        }
        if (!IsDirectory((plan.engineContent / "config").View())) {
            return std::unexpected(Format("the package has no '{}'", (plan.engineContent / "config").View()));
        }
        auto libraries = ListLibraries(plan.binaries, StringView(plan.program.data(), plan.program.size()));
        if (!libraries) {
            return std::unexpected(libraries.error());
        }
        plan.libraries = eastl::move(*libraries);
        auto output = ResolveOutput(request.output, plan.project, *roots, contents.Parent());
        if (!output) {
            return std::unexpected(output.error());
        }
        plan.output = eastl::move(*output);
        auto config = PlayApplicationConfig(plan.project.folder, *roots);
        if (!config) {
            return std::unexpected(config.error());
        }
        plan.applicationConfig = eastl::move(*config);
        plan.infoPlist = InfoPlist(plan.project);
        return plan;
    }

    int RunExportApp(const ExportAppPlan& plan, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel) {
        return AppExport(plan, log, runTool, cancel).Run();
    }

}  // namespace BECore
