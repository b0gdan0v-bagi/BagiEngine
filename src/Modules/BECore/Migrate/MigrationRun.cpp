#include "MigrationRun.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Migrate/MigrationFile.h>
#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/XmlTextParser.h>
#include <BECore/Text/Utf8.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kContentFolder = "config";
        constexpr StringView kContentExtension = ".xml";

        /// Not searched unless below a `config` folder: the engine loads all of one
        constexpr Array<StringView, 6> kSkippedFolders{".git", "node_modules", ".venv", "external", "__pycache__", kProjectBackupFolder};
        constexpr StringView kSkippedFolderPrefix = "build";

        /// At the root: a game's engine, whose content is not the game's. Its own repository or this tool tell it from a folder of that name
        constexpr StringView kEngineFolder = "engine";
        constexpr StringView kRepositoryMark = ".git";
        constexpr StringView kEngineMark = "tools/migrate/migrate.py";

        /// The files of a `config` folder that carry no version and a step may rewrite
        struct DocumentKind {
            StringView root;
            /// Empty: any name; a `<root>` config is told apart by its name alone
            StringView fileName;
        };

        constexpr Array<DocumentKind, 8> kDocumentKinds{
            DocumentKind{"Bindings", ""},
            DocumentKind{"PanelAsset", ""},
            DocumentKind{"root", "GamesConfig.xml"},
            DocumentKind{"root", "ApplicationConfig.xml"},
            DocumentKind{"root", "GameWidgetsConfig.xml"},
            DocumentKind{"root", "WidgetsConfig.xml"},
            DocumentKind{"root", "GameParticlePresets.xml"},
            DocumentKind{"root", "GameFieldHelpConfig.xml"},
        };

        bool IsDocument(StringView rootName, StringView fileName) {
            return eastl::any_of(kDocumentKinds.begin(), kDocumentKinds.end(),
                                 [rootName, fileName](const DocumentKind& kind) { return kind.root == rootName && (kind.fileName.empty() || kind.fileName == fileName); });
        }

        struct ScannedFile {
            Path path;
            String rel;  ///< Below the root, `/` between the names
        };

        /// Unread: a file or a folder of a `config` folder that cannot be read, so what it holds is not known
        CORE_ENUM(ProcessedKind, uint8_t, Content, Document, Manifest, Unread)

        struct Processed {
            MigrationFileResult result;
            Path path;
            ProcessedKind kind = ProcessedKind::Content;
            /// A run that stopped left this text under the new name already: only the old file is left to remove
            bool newNameWritten = false;
        };

        /// In the order of the folders, a folder's own files before the folders in it
        struct Scan {
            Vector<ScannedFile> content;
            Vector<ScannedFile> documents;
            Vector<ScannedFile> manifests;
            Vector<Processed> unread;
        };

        Processed Unreadable(const Path& path, StringView rel, StringView reason, ProcessedKind kind) {
            Processed entry;
            entry.path = path;
            entry.kind = kind;
            entry.result.rel = String(rel);
            entry.result.error = Format("{}: cannot be read: {}", rel, reason);
            return entry;
        }

        /// Past the @p terminator found from @p from on, or npos
        size_t PastTerminator(StringView text, size_t from, StringView terminator) {
            const size_t found = text.find(terminator.data(), from, terminator.size());
            return found == StringView::npos ? StringView::npos : found + terminator.size();
        }

        /// Past the `>` of a document type declaration whose name starts at @p at, or npos
        size_t PastDoctype(StringView text, size_t at) {
            while (at < text.size() && text[at] != '>') {
                at = text[at] == '[' ? PastTerminator(text, at + 1, "]") : at + 1;
            }
            return at < text.size() ? at + 1 : StringView::npos;
        }

        /// The name of the root element, read without parsing, so a file that is no content file is not judged by its syntax
        StringView SniffRootName(StringView text) {
            constexpr StringView kBlanks = " \t\r\n\f\v";
            constexpr StringView kNameEnd = " \t\r\n\f\v/>";
            size_t at = text.size() - Utf8::WithoutByteOrderMark(text).size();
            while (at < text.size()) {
                const StringView rest = text.substr(at);
                size_t past = StringView::npos;
                if (kBlanks.find(rest.front()) != StringView::npos) {
                    past = at + 1;
                } else if (rest.starts_with("<?")) {
                    past = PastTerminator(text, at + 2, "?>");
                } else if (rest.starts_with("<!--")) {
                    past = PastTerminator(text, at + 4, "-->");
                } else if (rest.starts_with("<!DOCTYPE")) {
                    past = PastDoctype(text, at + 9);
                }
                if (past == StringView::npos) {
                    break;
                }
                at = past;
            }
            if (at >= text.size() || text[at] != '<') {
                return {};
            }
            size_t end = at + 1;
            while (end < text.size() && kNameEnd.find(text[end]) == StringView::npos) {
                ++end;
            }
            return text.substr(at + 1, end - at - 1);
        }

        std::expected<String, String> RootNameOf(const Path& file) {
            auto text = ReadTextFile(file.View());
            if (!text) {
                return std::unexpected(std::move(text.error()));
            }
            return String(SniffRootName(*text));
        }

        /// At a root that is itself a `config` folder, which is otherwise searched whole: what a run or a tool writes beside the content
        bool IsSkippedAtContentRoot(StringView name) {
            return name == kRepositoryMark || name == kProjectBackupFolder || name.starts_with(kSkippedFolderPrefix);
        }

        bool IsSkippedFolder(const Path& parent, bool parentIsRoot, StringView name) {
            if (eastl::find(kSkippedFolders.begin(), kSkippedFolders.end(), name) != kSkippedFolders.end() || name.starts_with(kSkippedFolderPrefix)) {
                return true;
            }
            if (!parentIsRoot || name != kEngineFolder) {
                return false;
            }
            const Path folder = parent / name;
            return GetFileInfo((folder / kRepositoryMark).View()).has_value() || GetFileInfo((folder / kEngineMark).View()).has_value();
        }

        /// Whether @p folder is the backup or the output folder of the run, whatever name reaches it
        bool IsRunTarget(const Path& folder, const MigrationRunOptions& options) {
            const auto is = [&folder](const Optional<Path>& target) { return target && IsSameFile(folder.View(), target->View()).value_or(false); };
            return is(options.backup) || is(options.out);
        }

        bool HoldsBackupMarker(const Path& folder) {
            return GetFileInfo((folder / kMigrationBackupMarker).View()).has_value();
        }

        /// Nothing when the scan of @p root does not reach @p folder below it (the root, outside it, left out by name), else whether it is a `config` folder or in one
        Optional<bool> ReachedInConfig(const Path& root, const Path& folder) {
            if (folder == root || !folder.IsUnder(root)) {
                return std::nullopt;
            }

            Path parent = root;
            bool inConfig = root.Filename().View() == kContentFolder;
            const Path rel = folder.Relative(root);
            for (StringView rest = rel.View(); !rest.empty();) {
                const size_t slash = rest.find('/');
                const StringView name = rest.substr(0, slash);
                rest = slash == StringView::npos ? StringView() : rest.substr(slash + 1);
                const bool isRoot = parent == root;
                if (inConfig ? isRoot && IsSkippedAtContentRoot(name) : IsSkippedFolder(parent, isRoot, name)) {
                    return std::nullopt;
                }
                inConfig = inConfig || name == kContentFolder;
                parent /= name;
            }
            return inConfig;
        }

        String RunTargetInConfig(const Path& folder) {
            return Format("the backup or output folder {} is in a `config` folder: the run would leave the content in it out", folder.View());
        }

        /// The refusal of a run that writes no source and so has no backup folder to mark, for a target that is a `config` folder or in one
        std::expected<void, String> CheckRunTarget(const Path& root, const Optional<Path>& target) {
            if (!target) {
                return {};
            }
            const auto resolved = WeaklyCanonicalPath(target->View());
            if (!resolved) {
                return std::unexpected(resolved.error());
            }
            if (ReachedInConfig(root, Path(*resolved)).value_or(false)) {
                return std::unexpected(RunTargetInConfig(Path(*resolved)));
            }
            return {};
        }

        /**
         * The folder to mark as the backup of a run that writes: nothing for one outside @p root or one the scan leaves out by name. An
         * error for one the marker cannot protect or would protect too much.
         */
        std::expected<Optional<Path>, String> BackupToMark(const Path& root, const Path& backup) {
            const auto resolved = WeaklyCanonicalPath(backup.View());
            if (!resolved) {
                return std::unexpected(resolved.error());
            }
            const Path folder(*resolved);
            const Optional<bool> inConfig = ReachedInConfig(root, folder);
            if (!inConfig) {
                return Optional<Path>();
            }

            if (*inConfig) {
                return std::unexpected(Format("the backup folder {} is in a `config` folder, which is searched whole: a later run would rewrite the originals", folder.View()));
            }
            if (IsDirectory(folder.View()) && !HoldsBackupMarker(folder)) {
                const auto empty = IsEmptyDirectory(folder.View());
                if (!empty) {
                    return std::unexpected(empty.error());
                }
                if (!*empty) {
                    return std::unexpected(Format("the backup folder {} holds files and no {}: marked as a backup, they would be left out of later runs", folder.View(), kMigrationBackupMarker));
                }
            }
            return Optional<Path>(folder);
        }

        std::expected<void, String> MarkBackup(const Path& folder) {
            if (HoldsBackupMarker(folder)) {
                return {};
            }
            if (auto made = CreateDirectories(folder.View()); !made) {
                return made;
            }
            return WriteFileAtomically((folder / kMigrationBackupMarker).View(), StringView("A migration keeps originals here; a later run does not enter this folder.\n"));
        }

        /**
         * The names in @p folder, sorted. A symbolic link to a folder is left out: it is not entered. `FileKind::Other` counts as a file: it is
         * also an offline file of Windows and an entry nothing can be told of, which the read then takes or refuses.
         */
        std::expected<void, String> ListFolder(const Path& folder, Vector<String>& files, Vector<String>& folders) {
            files.clear();
            folders.clear();
            auto listed = WalkDirectory(folder.View(), WalkMode::Folder, [&folder, &files, &folders](StringView name, FileKind kind) {
                if (kind != FileKind::Directory) {
                    files.emplace_back(name);
                } else if (!IsSymbolicLink((folder / name).View())) {
                    folders.emplace_back(name);
                }
                return true;
            });
            eastl::sort(files.begin(), files.end());
            eastl::sort(folders.begin(), folders.end());
            return listed;
        }

        /// The error is the root that cannot be listed. A folder below it that cannot is unread when it is of a `config` folder
        std::expected<Scan, String> ScanFolder(const Path& root, const MigrationRunOptions& options) {
            struct PendingFolder {
                Path path;
                String rel;  ///< Empty for the root
                bool inConfig = false;
            };

            Scan scan;
            Vector<PendingFolder> pending;
            pending.push_back({root, {}, root.Filename().View() == kContentFolder});
            Vector<String> files;
            Vector<String> folders;
            while (!pending.empty()) {
                const PendingFolder folder = std::move(pending.back());
                pending.pop_back();
                const auto listed = ListFolder(folder.path, files, folders);
                if (!listed && folder.rel.empty()) {
                    return std::unexpected(listed.error());
                }
                if (!listed && folder.inConfig) {
                    scan.unread.push_back(Unreadable(folder.path, folder.rel, listed.error(), ProcessedKind::Unread));
                }
                const auto relOf = [&folder](const String& name) { return folder.rel.empty() ? name : Format("{}/{}", folder.rel, name); };
                for (const String& name : files) {
                    const bool inContent = folder.inConfig && StringView(name).ends_with(kContentExtension);
                    const bool isManifest = StringView(name) == kProjectManifestFile;
                    if (!inContent && !isManifest) {
                        continue;
                    }
                    const Path file = folder.path / name;
                    const auto rootName = RootNameOf(file);
                    if (!rootName) {
                        // Outside `config` only a manifest is read, which is no document
                        scan.unread.push_back(Unreadable(file, relOf(name), rootName.error(), folder.inConfig ? ProcessedKind::Unread : ProcessedKind::Manifest));
                        continue;
                    }
                    if (inContent && IsContentRoot(*rootName)) {
                        scan.content.push_back({file, relOf(name)});
                    } else if (inContent && IsDocument(*rootName, name)) {
                        scan.documents.push_back({file, relOf(name)});
                    }
                    if (isManifest && *rootName == kProjectManifestElement) {
                        scan.manifests.push_back({file, relOf(name)});
                    }
                }
                // Pushed last to first, so that they are taken first to last
                for (auto name = folders.rbegin(); name != folders.rend(); ++name) {
                    const bool skipped = folder.inConfig ? folder.rel.empty() && IsSkippedAtContentRoot(*name) : IsSkippedFolder(folder.path, folder.rel.empty(), *name);
                    if (skipped) {
                        continue;
                    }
                    Path child = folder.path / *name;
                    const bool inConfig = folder.inConfig || StringView(*name) == kContentFolder;
                    const bool isTarget = IsRunTarget(child, options);
                    // Reached by a name the check of the targets does not know, such as another case
                    if (isTarget && inConfig) {
                        return std::unexpected(RunTargetInConfig(child));
                    }
                    if (isTarget || (!inConfig && HoldsBackupMarker(child))) {
                        continue;
                    }
                    pending.push_back({std::move(child), relOf(*name), inConfig});
                }
            }
            return scan;
        }

        using ProcessFunction = MigrationFileResult (*)(StringView, StringView, const MigrationRegistry&);

        Processed ProcessOne(const ScannedFile& file, ProcessedKind kind, ProcessFunction process, const MigrationRegistry& registry) {
            const auto bytes = ReadTextFile(file.path.View());
            if (!bytes) {
                return Unreadable(file.path, file.rel, bytes.error(), kind);
            }
            Processed entry;
            entry.path = file.path;
            entry.kind = kind;
            entry.result = process(file.rel, *bytes, registry);
            return entry;
        }

        /// Whether the name is in use, by a link that points nowhere too: opening such a link would write where it points
        bool IsTaken(const Path& path) {
            return GetFileInfo(path.View()).has_value() || IsSymbolicLink(path.View());
        }

        /// Whether @p target is a file of its own, not a link and not @p source under another name, that holds exactly @p text
        bool HoldsRenamedText(const Path& source, const Path& target, StringView text) {
            if (IsSymbolicLink(target.View()) || IsSameFile(source.View(), target.View()).value_or(true)) {
                return false;
            }
            const auto kept = ReadTextFile(target.View());
            return kept && StringView(*kept) == text;
        }

        /// A rename onto a file that exists would lose it, unless it is the other half of this very rename
        void CheckNewName(Processed& entry) {
            MigrationFileResult& result = entry.result;
            if (!result.renamedTo) {
                return;
            }
            const Path target = entry.path.Parent() / *result.renamedTo;
            if (!IsTaken(target)) {
                return;
            }
            if (result.after && HoldsRenamedText(entry.path, target, *result.after)) {
                entry.newNameWritten = true;
                return;
            }
            result.error = Format("{}: cannot be renamed to {}: a file of that name exists", result.rel, *result.renamedTo);
            result.after.reset();
        }

        /// In the order of writing. Documents go first, since only the content files say that a project is old and one stamped before a
        /// document failed would not be migrated again; a manifest goes last, after what is below it
        Vector<Processed> ProcessFiles(Scan scan, const MigrationRegistry& registry) {
            Vector<Processed> processed = std::move(scan.unread);
            for (const ScannedFile& file : scan.documents) {
                processed.push_back(ProcessOne(file, ProcessedKind::Document, &ProcessDocumentFile, registry));
                CheckNewName(processed.back());
            }
            for (const ScannedFile& file : scan.content) {
                processed.push_back(ProcessOne(file, ProcessedKind::Content, &ProcessContentFile, registry));
            }
            for (const ScannedFile& file : scan.manifests) {
                const auto bytes = ReadTextFile(file.path.View());
                if (!bytes) {
                    processed.push_back(Unreadable(file.path, file.rel, bytes.error(), ProcessedKind::Manifest));
                } else if (Optional<MigrationFileResult> result = ProcessManifest(file.rel, *bytes, registry)) {
                    processed.push_back({std::move(*result), file.path, ProcessedKind::Manifest});
                }
            }
            return processed;
        }

        String Counted(size_t count, StringView noun) {
            return Format("{} {}{}", count, noun, count == 1 ? "" : "s");
        }

        String Place(StringView rel, uint32_t line) {
            return line == 0 ? String(rel) : Format("{}:{}", rel, line);
        }

        void ReportChanges(const Processed& processed, String& output) {
            const MigrationFileResult& result = processed.result;
            if (result.manifestStamp) {
                AppendFormat(output, "{}: {}\n", result.rel, *result.manifestStamp);
            }
            for (const MigrationApplied& applied : result.applied) {
                const size_t count = applied.notes.size();
                const String changed = count == 0 ? String("no element changed") : Counted(count, "element");
                if (processed.kind == ProcessedKind::Document) {
                    AppendFormat(output, "{}: {}: {}\n", result.rel, applied.step.name, changed);
                } else {
                    AppendFormat(output, "{}: {} to {} ({}): {}\n", result.rel, applied.step.fromVersion, applied.step.fromVersion + 1, applied.step.name, changed);
                }
                for (const MigrationNote& note : applied.notes) {
                    AppendFormat(output, "  {}: {}\n", Place(result.rel, note.line), note.text);
                }
            }
            if (result.renamedTo) {
                AppendFormat(output, "{}: renamed to {}\n", result.rel, *result.renamedTo);
            }
        }

        void ReportPending(const Processed& processed, String& output) {
            const MigrationFileResult& result = processed.result;
            String steps = result.manifestStamp.value_or(String());
            for (const MigrationApplied& applied : result.applied) {
                const StringView separator = steps.empty() ? "" : ", ";
                if (processed.kind == ProcessedKind::Document) {
                    AppendFormat(steps, "{}{}", separator, applied.step.name);
                } else {
                    AppendFormat(steps, "{}{} to {}", separator, applied.step.fromVersion, applied.step.fromVersion + 1);
                }
            }
            AppendFormat(output, "{}: needs migration ({})\n", result.rel, steps);
        }

        void ReportProblems(const MigrationFileResult& result, String& errors) {
            if (result.error) {
                AppendFormat(errors, "{}\n", *result.error);
            }
            for (const MigrationFailure& failure : result.failures) {
                AppendFormat(errors, "{}: {}: {}\n", Place(result.rel, failure.note.line), failure.step.name, failure.note.text);
            }
            if (!result.failures.empty()) {
                AppendFormat(errors, "{}: not changed: a step failed\n", result.rel);
            }
        }

        /// On the disk before the call returns; nothing stays of a copy that failed
        std::expected<void, String> WriteNewFile(const Path& path, StringView bytes) {
            auto file = File::Open(path.View(), FileMode::CreateNew);
            if (!file) {
                return std::unexpected(std::move(file.error()));
            }
            std::expected<void, String> written = file->Write(bytes);
            if (written) {
                written = file->Sync();
            }
            if (written) {
                written = file->Close();
            }
            if (!written) {
                *file = File{};
                static_cast<void>(RemoveFile(path.View()));
            }
            return written;
        }

        /**
         * Copies @p file as it is on the disk to @p first. Nothing is written over: a copy with other bytes stays and this one takes
         * the next free `<name>.<n>`.
         */
        std::expected<void, String> BackUp(const Path& file, const Path& first) {
            const auto bytes = ReadTextFile(file.View());
            if (!bytes) {
                return std::unexpected(bytes.error());
            }
            if (auto made = CreateDirectories(first.Parent().View()); !made) {
                return made;
            }
            Path candidate = first;
            for (uint32_t number = 2; IsTaken(candidate); ++number) {
                // A link, or the file itself under another name, is no copy of it
                if (!IsSymbolicLink(candidate.View())) {
                    const auto same = IsSameFile(candidate.View(), file.View());
                    if (!same) {
                        return std::unexpected(same.error());
                    }
                    if (!*same) {
                        const auto kept = ReadTextFile(candidate.View());
                        if (!kept) {
                            return std::unexpected(kept.error());
                        }
                        if (*kept == *bytes) {
                            return {};
                        }
                    }
                }
                candidate = Path(Format("{}.{}", first.View(), number));
            }
            return WriteNewFile(candidate, *bytes);
        }

        /// Puts the new text of a file where the options say, under its new name when it has one: the old file goes after that
        std::expected<void, String> WriteResult(const Processed& processed, const MigrationRunOptions& options) {
            const String& text = *processed.result.after;
            const Optional<String>& renamedTo = processed.result.renamedTo;
            if (options.out) {
                const Path rel(processed.result.rel);
                if (auto written = WriteFileAtomically((*options.out / (renamedTo ? rel.Parent() / *renamedTo : rel).View()).View(), text, WriteDurability::Flushed); !written) {
                    return std::unexpected(Format("cannot be written: {}", written.error()));
                }
                return {};
            }
            if (options.check) {
                return {};
            }
            const Path target = renamedTo ? processed.path.Parent() / *renamedTo : processed.path;
            // Two files of a run may want one name
            if (renamedTo && !processed.newNameWritten && IsTaken(target)) {
                return std::unexpected(Format("cannot be renamed to {}: a file of that name exists", *renamedTo));
            }
            if (options.backup) {
                if (auto kept = BackUp(processed.path, *options.backup / processed.result.rel); !kept) {
                    return std::unexpected(Format("cannot be backed up, so it is not changed: {}", kept.error()));
                }
            }
            if (!processed.newNameWritten) {
                if (auto written = WriteFileAtomically(target.View(), text); !written) {
                    return std::unexpected(Format("cannot be written: {}", written.error()));
                }
            }
            if (renamedTo) {
                if (auto removed = RemoveFile(processed.path.View()); !removed) {
                    return std::unexpected(Format("is written as {} and cannot be removed: {}", *renamedTo, removed.error()));
                }
            }
            return {};
        }

        /// Whether a file below the folder of the manifest @p rel is among @p unfinished
        bool HasUnfinishedBelow(StringView rel, const Vector<StringView>& unfinished) {
            const StringView folder = rel.substr(0, rel.size() - kProjectManifestFile.size());
            return eastl::any_of(unfinished.begin(), unfinished.end(), [folder](StringView other) { return other.starts_with(folder); });
        }

    }  // namespace

    MigrationRunReport RunMigration(const Path& root, const MigrationRegistry& registry, const MigrationRunOptions& options) {
        MigrationRunReport report;
        // Resolved, so that a `config` folder reached by another name is still one
        const auto folder = CanonicalPath(root.View());
        if (!folder || !IsDirectory(Path(*folder))) {
            AppendFormat(report.errors, "migrate: {} is not a folder\n", root.View());
            report.exitCode = kMigrationExitError;
            return report;
        }
        Optional<Path> mark;
        if (options.backup && !options.check && !options.out) {
            auto planned = BackupToMark(Path(*folder), *options.backup);
            if (!planned) {
                AppendFormat(report.errors, "migrate: {}\n", planned.error());
                report.exitCode = kMigrationExitError;
                return report;
            }
            mark = std::move(*planned);
        } else {
            for (const Optional<Path>* target : {&options.out, &options.backup}) {
                if (const auto allowed = CheckRunTarget(Path(*folder), *target); !allowed) {
                    AppendFormat(report.errors, "migrate: {}\n", allowed.error());
                    report.exitCode = kMigrationExitError;
                    return report;
                }
            }
        }
        auto scan = ScanFolder(Path(*folder), options);
        if (!scan) {
            AppendFormat(report.errors, "migrate: {}\n", scan.error());
            report.exitCode = kMigrationExitError;
            return report;
        }

        // Every file is processed before one is written
        const Vector<Processed> processed = ProcessFiles(std::move(*scan), registry);
        // Before the first write, and also when no file needs a copy: a caller may put originals of its own there
        if (mark) {
            if (const auto marked = MarkBackup(*mark); !marked) {
                AppendFormat(report.errors, "migrate: the backup folder cannot be marked: {}\n", marked.error());
                report.exitCode = kMigrationExitError;
                return report;
            }
        }
        size_t changed = 0;
        size_t current = 0;
        size_t failed = 0;
        size_t documents = 0;
        size_t manifests = 0;
        size_t unread = 0;
        const bool inPlace = !options.check && !options.out;
        bool documentFailed = false;
        Vector<StringView> unfinished;
        for (const Processed& entry : processed) {
            const MigrationFileResult& result = entry.result;
            documents += entry.kind == ProcessedKind::Document ? 1 : 0;
            manifests += entry.kind == ProcessedKind::Manifest ? 1 : 0;
            unread += entry.kind == ProcessedKind::Unread ? 1 : 0;
            const auto fail = [&]() {
                ++failed;
                unfinished.push_back(result.rel);
                // What was not read may be a document
                documentFailed = documentFailed || entry.kind == ProcessedKind::Document || entry.kind == ProcessedKind::Unread;
            };
            if (!result.Ok()) {
                fail();
                ReportProblems(result, report.errors);
                continue;
            }
            if (!result.after) {
                ++current;
                continue;
            }
            if (entry.kind == ProcessedKind::Manifest && HasUnfinishedBelow(result.rel, unfinished)) {
                ++failed;
                AppendFormat(report.errors, "{}: not stamped: a file of its project failed\n", result.rel);
                continue;
            }
            if (entry.kind == ProcessedKind::Content && inPlace && documentFailed) {
                fail();
                AppendFormat(report.errors, "{}: not changed: a document failed\n", result.rel);
                continue;
            }
            if (options.check) {
                ReportPending(entry, report.output);
            } else {
                ReportChanges(entry, report.output);
            }
            if (const auto written = WriteResult(entry, options); !written) {
                fail();
                AppendFormat(report.errors, "{}: {}\n", result.rel, written.error());
                continue;
            }
            ++changed;
        }

        const StringView verb = options.check ? "need migration" : (options.out ? "would change" : "changed");
        String found = Counted(processed.size() - documents - manifests - unread, "content file");
        if (documents > 0) {
            AppendFormat(found, ", {}", Counted(documents, "document"));
        }
        if (manifests > 0) {
            AppendFormat(found, ", {}", Counted(manifests, "project manifest"));
        }
        if (unread > 0) {
            AppendFormat(found, ", {}", Counted(unread, "unread path"));
        }
        AppendFormat(report.output, "migrate: {}: {} {}, {} current, {} failed\n", found, changed, verb, current, failed);
        if (failed > 0) {
            report.exitCode = kMigrationExitError;
        } else if (options.check && changed > 0) {
            report.exitCode = kMigrationExitPending;
        }
        return report;
    }

}  // namespace BECore::Migrate
