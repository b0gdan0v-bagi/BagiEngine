#include "ProjectHistory.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectFileList.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/FileSystem/ProjectHistoryIndex.h>
#include <BECore/FileSystem/ProjectHistoryRecord.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/Sha256.h>
#include <chrono>

namespace BECore {

    using namespace ProjectHistoryDetail;

    namespace {

        constexpr StringView kObjectsFolder = "objects";
        /// The object being copied, before its digest names it
        constexpr StringView kIncomingObject = "incoming.tmp";
        constexpr StringView kIgnoreFile = ".gitignore";

        constexpr size_t kPieceBytes = 64 * 1024;
        constexpr size_t kPointsAlwaysKept = 2;

        struct Content {
            String digest;
            uint64_t size = 0;
        };

        struct CaptureRequest {
            StringView author;
            StringView label;
            /// Every file is read, whatever its size and write time say
            bool readAll = false;
            bool prune = true;
            /// The files a restore wrote, with the maker of the content each got
            const HashMap<String, String>* restored = nullptr;
        };

        struct Captured {
            /// The files as they are now, under the number of the point that holds them
            HistoryRecord current;
            bool made = false;
        };

        using PieceSink = FunctionRef<std::expected<void, String>(Span<const uint8_t>)>;

        Path HistoryRoot(const Path& folder) {
            return folder / kProjectBackupFolder / kProjectHistoryFolder;
        }

        const HistoryFile* FindFile(const Vector<HistoryFile>& files, StringView path) {
            const auto found = std::lower_bound(files.begin(), files.end(), path, [](const HistoryFile& file, StringView name) { return StringView(file.path) < name; });
            return found != files.end() && StringView(found->path) == path ? &*found : nullptr;
        }

        /// Whether @p path is one of @p leftOut or lies below one; ignores ASCII case, as the file system of the project may
        bool IsCovered(const Vector<String>& leftOut, StringView path) {
            return std::any_of(leftOut.begin(), leftOut.end(),
                               [path](const String& entry) { return AsciiText::StartsWithIgnoreCase(path, entry) && (path.size() == entry.size() || path[entry.size()] == '/'); });
        }

        /// Whether one of @p leftOut lies below the folder @p folder
        bool HasBelow(const Vector<String>& leftOut, StringView folder) {
            return std::any_of(leftOut.begin(), leftOut.end(),
                               [folder](const String& entry) { return entry.size() > folder.size() && entry[folder.size()] == '/' && AsciiText::StartsWithIgnoreCase(entry, folder); });
        }

        /// Reads @p file in pieces into @p sink; the digest and size are of what was read
        std::expected<Content, String> ReadPieces(const Path& file, Vector<uint8_t>& piece, PieceSink sink) {
            auto opened = File::Open(file.View(), FileMode::Read);
            if (!opened) {
                return std::unexpected(std::move(opened.error()));
            }
            piece.resize(kPieceBytes);
            Sha256Hasher hasher;
            Content content;
            size_t read = 0;
            do {
                const auto got = opened->Read(piece.data(), piece.size());
                if (!got) {
                    return std::unexpected(Format("'{}': {}", file.View(), got.error()));
                }
                read = *got;
                hasher.Update({piece.data(), read});
                content.size += read;
                if (auto taken = sink({piece.data(), read}); !taken) {
                    return std::unexpected(std::move(taken.error()));
                }
            } while (read == piece.size());
            content.digest = Sha256Hex(hasher.Finish());
            return content;
        }

        std::expected<Content, String> HashFile(const Path& file, Vector<uint8_t>& piece) {
            return ReadPieces(file, piece, [](Span<const uint8_t>) -> std::expected<void, String> { return {}; });
        }

        /// Looks at the size only, which tells a copy cut short but not one with other bytes of the same length
        bool HasObject(const Path& history, StringView digest, uint64_t size) {
            const Optional<FileInfo> info = GetFileInfo((history / kObjectsFolder / digest).View());
            return info && info->kind == FileKind::File && info->size == size;
        }

        /// Reads the whole copy: whether it still is the content it is named by
        bool IsSoundObject(const Path& history, StringView digest, Vector<uint8_t>& piece) {
            const auto content = HashFile(history / kObjectsFolder / digest, piece);
            return content && content->digest == digest;
        }

        /// Copies the content of @p source into the objects, unless a sound copy is there. Nothing when @p source cannot be read; an error is a
        /// failure of the store
        std::expected<Optional<Content>, String> StoreObject(const Path& history, const Path& source, Vector<uint8_t>& piece) {
            const auto unread = [](StringView why) {
                LOG_WARNING("[ProjectHistory] Left out of the point: {}", why);
                return Optional<Content>();
            };
            auto seen = HashFile(source, piece);
            if (!seen) {
                return unread(seen.error());
            }
            if (HasObject(history, seen->digest, seen->size) && IsSoundObject(history, seen->digest, piece)) {
                return Optional<Content>(std::move(*seen));
            }
            const Path incoming = history / kObjectsFolder / kIncomingObject;
            auto out = File::Open(incoming.View(), FileMode::Write);
            if (!out) {
                return std::unexpected(std::move(out.error()));
            }
            bool storeFailed = false;
            auto copied = ReadPieces(source, piece, [&out, &storeFailed](Span<const uint8_t> bytes) {
                auto written = out->Write(bytes.data(), bytes.size());
                storeFailed = !written.has_value();
                return written;
            });
            auto closed = out->Close();
            if (!copied && !storeFailed) {
                static_cast<void>(RemoveFile(incoming.View()));
                return unread(copied.error());
            }
            std::expected<void, String> kept;
            if (!copied) {
                kept = std::unexpected(copied.error());
            } else if (!closed) {
                kept = std::move(closed);
            } else {
                // Named by the bytes that were copied: the source may have been written between the two readings
                kept = RenameFile(incoming.View(), (history / kObjectsFolder / copied->digest).View());
            }
            if (!kept) {
                static_cast<void>(RemoveFile(incoming.View()));
                return std::unexpected(Format("'{}' cannot be copied into the history: {}", source.View(), kept.error()));
            }
            return Optional<Content>(std::move(*copied));
        }

        std::expected<void, String> PrepareStore(const Path& history) {
            for (const StringView folder : {kObjectsFolder, kPointsFolder}) {
                if (auto made = CreateDirectories((history / folder).View()); !made) {
                    return made;
                }
            }
            const Path ignore = history / kIgnoreFile;
            if (GetFileInfo(ignore.View())) {
                return {};
            }
            return WriteFileAtomically(ignore.View(), StringView("*\n"), WriteDurability::Flushed);
        }

        /// Drops the oldest points past the limits, then the contents no point names
        void Prune(const Path& history, const ProjectHistoryLimits& limits, ProjectHistoryIndex& index) {
            // Listed before the records are looked at: a record another editor writes in between still names its contents
            Vector<String> objects;
            uint64_t stored = 0;
            const Path folder = history / kObjectsFolder;
            const auto walked = WalkDirectory(folder.View(), WalkMode::Folder, [&](StringView name, FileKind kind) {
                if (kind == FileKind::File && (IsDigestName(name) || name == kIncomingObject)) {
                    objects.emplace_back(name);
                    if (const Optional<FileInfo> info = GetFileInfo((folder / name).View())) {
                        stored += info->size;
                    }
                }
                return true;
            });
            if (!walked) {
                LOG_WARNING("[ProjectHistory] {}", walked.error());
                return;
            }
            if (const auto synced = index.Sync(); !synced) {
                LOG_WARNING("[ProjectHistory] {}", synced.error());
                return;
            }
            if (index.Count() <= limits.maxPoints && stored <= limits.maxStoreBytes) {
                return;
            }

            // The oldest first, so that a stop in the middle leaves the newer ones whole
            while (index.Count() > kPointsAlwaysKept && (index.Count() > limits.maxPoints || index.Bytes() > limits.maxStoreBytes)) {
                if (const auto removed = RemoveFile(RecordPath(history, index.OldestNumber()).View()); !removed) {
                    LOG_WARNING("[ProjectHistory] {}", removed.error());
                    return;
                }
                index.DropOldest();
            }
            // A record that does not read may be a newer editor's: what it names is not known, so nothing is removed. Nor when no record is
            // found, though one was just written
            if (index.Count() == 0 || !index.AllRead()) {
                return;
            }
            for (const String& name : objects) {
                if (!index.Names(name)) {
                    if (const auto removed = RemoveFile((folder / name).View()); !removed) {
                        LOG_WARNING("[ProjectHistory] {}", removed.error());
                    }
                }
            }
        }

        std::expected<Captured, String> CapturePoint(const Path& folder, const ProjectHistoryLimits& limits, const CaptureRequest& request, ProjectHistoryIndex& index) {
            const Path history = HistoryRoot(folder);
            if (auto prepared = PrepareStore(history); !prepared) {
                return std::unexpected(std::move(prepared.error()));
            }
            const auto numbers = ListNumbers(history);
            if (!numbers) {
                return std::unexpected(numbers.error());
            }
            Optional<HistoryRecord> newest;
            for (size_t left = numbers->size(); left > 0 && !newest; --left) {
                if (auto record = index.Read((*numbers)[left - 1])) {
                    newest = std::move(*record);
                } else {
                    LOG_WARNING("[ProjectHistory] {}", record.error().message);
                }
            }
            Vector<String> unreadable;
            const auto listed = ListProjectFiles(folder, nullptr, &unreadable);
            if (!listed) {
                return std::unexpected(listed.error());
            }
            const auto refuseName = [](StringView path) { return std::unexpected(Format("'{}' has a name the history cannot keep", path)); };
            for (const String& path : unreadable) {
                if (!IsRecordPath(path)) {
                    return refuseName(path);
                }
                LOG_WARNING("[ProjectHistory] Left out of the point: '{}' cannot be read", path);
            }

            Captured captured;
            HistoryRecord& current = captured.current;
            current.leftOut = std::move(unreadable);
            Vector<uint8_t> piece;
            for (const ProjectFileEntry& entry : *listed) {
                if (!IsRecordPath(entry.path)) {
                    return refuseName(entry.path);
                }
                const HistoryFile* old = newest ? FindFile(newest->files, entry.path) : nullptr;
                const String* restored = nullptr;
                if (request.restored != nullptr) {
                    const auto found = request.restored->find(entry.path);
                    restored = found != request.restored->end() ? &found->second : nullptr;
                }
                const bool unmoved = old != nullptr && old->size == entry.size && old->modifyTimeNs == entry.modifyTimeNs;

                HistoryFile file{entry.path, entry.size, entry.modifyTimeNs, {}, {}};
                bool same = false;
                if (entry.size > limits.maxFileBytes) {
                    same = unmoved && old->digest.empty();
                } else if (unmoved && !request.readAll && restored == nullptr && !old->digest.empty() && HasObject(history, old->digest, old->size)) {
                    file.digest = old->digest;
                    same = true;
                } else {
                    auto content = StoreObject(history, folder / entry.path, piece);
                    if (!content) {
                        return std::unexpected(std::move(content.error()));
                    }
                    if (!*content) {
                        current.leftOut.push_back(entry.path);
                        continue;
                    }
                    file.digest = std::move((*content)->digest);
                    file.size = (*content)->size;
                    same = old != nullptr && old->digest == file.digest;
                }

                if (same) {
                    file.author = old->author;
                } else {
                    // What was left out and reads now may have been anyone's work: never that of who happens to call
                    const bool cameBack = old == nullptr && newest && IsCovered(newest->leftOut, entry.path);
                    if (restored != nullptr) {
                        file.author = *restored;
                    } else if (!cameBack) {
                        file.author = String(request.author);
                    }
                    if (newest) {
                        (old != nullptr ? current.changed : current.added).push_back(file.path);
                    }
                }
                current.files.push_back(std::move(file));
            }
            std::sort(current.leftOut.begin(), current.leftOut.end());

            if (newest) {
                for (const HistoryFile& old : newest->files) {
                    if (FindFile(current.files, old.path) != nullptr || IsCovered(current.leftOut, old.path)) {
                        continue;
                    }
                    current.removed.push_back(old.path);
                    // A moved file: the content stays its maker's. A restore brings each file's maker with it
                    if (request.restored != nullptr) {
                        continue;
                    }
                    for (HistoryFile& file : current.files) {
                        if (!old.digest.empty() && file.digest == old.digest && FindFile(newest->files, file.path) == nullptr && !IsCovered(newest->leftOut, file.path)) {
                            file.author = old.author;
                        }
                    }
                }
                if (current.added.empty() && current.changed.empty() && current.removed.empty() && current.leftOut == newest->leftOut) {
                    current.number = newest->number;
                    return captured;
                }
            }

            current.number = numbers->empty() ? 1 : numbers->back() + 1;
            current.timeMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            current.author = String(request.author);
            current.label = String(request.label);
            if (auto written = WriteRecord(history, current); !written) {
                return std::unexpected(std::move(written.error()));
            }
            captured.made = true;
            if (request.prune) {
                Prune(history, limits, index);
            }
            return captured;
        }

        /// What a restore does to the files, each list in the order of the paths
        struct RestorePlan {
            /// As the point holds them
            Vector<HistoryFile> writes;
            Vector<String> removes;
            Vector<String> left;
        };

        RestorePlan PlanRestore(const HistoryRecord& target, const HistoryRecord& current, const Vector<String>& paths) {
            RestorePlan plan;
            for (const String& path : paths) {
                // Neither written nor removed: a state with no copy has no way back
                if (IsCovered(target.leftOut, path) || IsCovered(current.leftOut, path)) {
                    plan.left.push_back(path);
                    continue;
                }
                const HistoryFile* then = FindFile(target.files, path);
                const HistoryFile* now = FindFile(current.files, path);
                if (then != nullptr && now != nullptr) {
                    const bool unkept = then->digest.empty() || now->digest.empty();
                    const bool same = unkept ? then->digest == now->digest && then->size == now->size && then->modifyTimeNs == now->modifyTimeNs : then->digest == now->digest;
                    if (!same) {
                        if (unkept) {
                            plan.left.push_back(path);
                        } else {
                            plan.writes.push_back(*then);
                        }
                    }
                } else if (then != nullptr) {
                    if (then->digest.empty()) {
                        plan.left.push_back(path);
                    } else {
                        plan.writes.push_back(*then);
                    }
                } else if (now != nullptr) {
                    if (now->digest.empty()) {
                        plan.left.push_back(path);
                    } else {
                        plan.removes.push_back(path);
                    }
                }
            }
            return plan;
        }

        /// Every file either of the two records names, and what either left out, sorted, each once
        Vector<String> FilesOf(const HistoryRecord& target, const HistoryRecord& current) {
            Vector<String> paths = target.leftOut;
            paths.insert(paths.end(), current.leftOut.begin(), current.leftOut.end());
            for (const Vector<HistoryFile>* files : {&target.files, &current.files}) {
                for (const HistoryFile& file : *files) {
                    paths.push_back(file.path);
                }
            }
            std::sort(paths.begin(), paths.end());
            paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
            return paths;
        }

        /// Whether a name on the way from @p folder to @p path, the last one included, is a symbolic link
        bool IsThroughLink(const Path& folder, const Path& path) {
            for (Path step = path; step != folder && step.IsUnder(folder); step = step.Parent()) {
                if (IsSymbolicLink(step.View())) {
                    return true;
                }
            }
            return false;
        }

        /// Whether only folders and files that go are below the folder @p path
        bool IsEmptiedBy(const Path& folder, const String& path, const HashSet<String>& removes) {
            const Path real = folder / path;
            bool emptied = true;
            const auto walked = WalkDirectory(real.View(), WalkMode::Tree, [&](StringView name, FileKind kind) {
                emptied = !IsSymbolicLink((real / name).View()) && (kind == FileKind::Directory || removes.find(Format("{}/{}", path, name)) != removes.end());
                return emptied;
            });
            return walked.has_value() && emptied;
        }

        /// Everything that can be told before the first write: whether each file of the plan may be written or removed, and each copy read
        std::expected<void, String> CheckPlan(const Path& folder, const Path& history, const RestorePlan& plan, const HistoryRecord& current) {
            const HashSet<String> removes(plan.removes.begin(), plan.removes.end());
            const auto linked = [](StringView path) { return std::unexpected(Format("'{}' is reached through a symbolic link", path)); };
            const auto blocked = [](StringView path, StringView what) { return std::unexpected(Format("'{}' cannot be written: {} is in its way", path, what)); };
            for (const String& path : plan.removes) {
                if (IsThroughLink(folder, folder / path)) {
                    return linked(path);
                }
            }
            Vector<uint8_t> piece;
            for (const HistoryFile& file : plan.writes) {
                const Path target = folder / file.path;
                // The write goes through this name (WriteFileAtomically)
                const String temp = Format("{}{}", file.path, kAtomicTempSuffix);
                if (IsThroughLink(folder, target) || IsSymbolicLink((folder / temp).View())) {
                    return linked(file.path);
                }
                if (IsCovered(current.leftOut, temp) || (FindFile(current.files, temp) != nullptr && removes.find(temp) == removes.end())) {
                    return blocked(file.path, "the file of its name with .tmp");
                }
                const auto content = HashFile(history / kObjectsFolder / file.digest, piece);
                if (!content || content->digest != file.digest || content->size != file.size) {
                    return std::unexpected(Format("The copy of '{}' is missing or damaged", file.path));
                }
                for (size_t slash = file.path.find('/'); slash != String::npos; slash = file.path.find('/', slash + 1)) {
                    const String above = file.path.substr(0, slash);
                    const Optional<FileInfo> info = GetFileInfo((folder / above).View());
                    if (info && info->kind != FileKind::Directory && removes.find(above) == removes.end()) {
                        return blocked(file.path, "a file");
                    }
                }
                const Optional<FileInfo> info = GetFileInfo(target.View());
                if (info && info->kind == FileKind::Directory) {
                    // IsEmptiedBy() passes over what it cannot list, and the removal of the folder would take it
                    if (HasBelow(current.leftOut, file.path)) {
                        return blocked(file.path, "a folder with entries that cannot be read");
                    }
                    if (!IsEmptiedBy(folder, file.path, removes)) {
                        return blocked(file.path, "a folder with files");
                    }
                } else if (info && FindFile(current.files, file.path) == nullptr) {
                    // A file system that ignores case: the name is taken by a file of another spelling, which may go only if it is removed
                    const bool goes = std::any_of(plan.removes.begin(), plan.removes.end(), [&file](const String& path) { return AsciiText::EqualsIgnoreCase(path, file.path); });
                    if (!goes) {
                        return blocked(file.path, "a file of another spelling");
                    }
                }
            }
            return {};
        }

        std::expected<void, String> ApplyPlan(const Path& folder, const Path& history, const RestorePlan& plan) {
            // The removals first: a file may go to make room for a folder, or for its name spelt in another case
            for (const String& path : plan.removes) {
                if (auto removed = RemoveFile((folder / path).View()); !removed) {
                    return removed;
                }
            }
            for (const HistoryFile& file : plan.writes) {
                const Path target = folder / file.path;
                if (IsDirectory(target.View())) {
                    if (auto removed = RemoveTree(target.View()); !removed) {
                        return removed;
                    }
                }
                const auto bytes = ReadFileBytes((history / kObjectsFolder / file.digest).View(), static_cast<size_t>(file.size));
                if (!bytes) {
                    return std::unexpected(bytes.error());
                }
                if (auto written = WriteFileAtomically(target.View(), Span<const uint8_t>{bytes->data(), bytes->size()}); !written) {
                    return written;
                }
            }
            return {};
        }

    }  // namespace

    ProjectHistory::ProjectHistory(Path folder, ProjectHistoryLimits limits) : _folder(std::move(folder)), _limits(limits), _index(MakeUnique<ProjectHistoryIndex>(HistoryRoot(_folder))) {}

    ProjectHistory::~ProjectHistory() = default;
    ProjectHistory::ProjectHistory(const ProjectHistory& other)
        : _folder(other._folder), _limits(other._limits), _leftOut(other._leftOut), _index(MakeUnique<ProjectHistoryIndex>(HistoryRoot(_folder))) {}

    ProjectHistory& ProjectHistory::operator=(const ProjectHistory& other) {
        return *this = ProjectHistory(other);
    }

    ProjectHistory::ProjectHistory(ProjectHistory&&) noexcept = default;
    ProjectHistory& ProjectHistory::operator=(ProjectHistory&&) noexcept = default;

    uint64_t ProjectHistory::RecordsRead() const {
        return _index->RecordsRead();
    }

    std::expected<Optional<uint64_t>, String> ProjectHistory::Capture(StringView author, StringView label) {
        auto captured = CapturePoint(_folder, _limits, {author, label}, *_index);
        if (!captured) {
            _leftOut.clear();
            return std::unexpected(std::move(captured.error()));
        }
        _leftOut = std::move(captured->current.leftOut);
        // Once for an instance, at its first capture, so that no later one has to read the whole store
        if (!_index->IsSynced()) {
            if (const auto synced = _index->Sync(); !synced) {
                LOG_WARNING("[ProjectHistory] {}", synced.error());
            }
        }
        return captured->made ? Optional<uint64_t>(captured->current.number) : Optional<uint64_t>();
    }

    std::expected<Vector<ProjectPoint>, String> ProjectHistory::Points() const {
        if (auto synced = _index->Sync(); !synced) {
            return std::unexpected(std::move(synced.error()));
        }
        return _index->Points();
    }

    std::expected<ProjectPoint, String> ProjectHistory::Point(uint64_t number) const {
        const Path history = HistoryRoot(_folder);
        auto record = _index->Read(number);
        if (!record) {
            return std::unexpected(std::move(record.error().message));
        }
        for (const HistoryFile& file : record->files) {
            if (!file.digest.empty() && !HasObject(history, file.digest, file.size)) {
                return std::unexpected(Format("Restore point {} lacks the copy of '{}'", number, file.path));
            }
        }
        return ToPoint(std::move(*record));
    }

    std::expected<ProjectRestore, String> ProjectHistory::Restore(uint64_t number, Span<const String> paths, StringView author, StringView label) {
        const Path history = HistoryRoot(_folder);
        const auto target = _index->Read(number);
        if (!target) {
            return std::unexpected(target.error().message);
        }
        const auto refuse = [number](StringView why) { return std::unexpected(Format("Nothing was restored from point {}: {}", number, why)); };
        for (const String& path : paths) {
            if (!IsRecordPath(path)) {
                return refuse(Format("'{}' is not a file of the project", path));
            }
        }

        // No author: what changed since the newest point is not the work of who restores. Nothing is pruned, the point restored from may be old
        const String beforeLabel = Format("Before restoring point {}", number);
        const auto before = CapturePoint(_folder, _limits, {.author = {}, .label = beforeLabel, .readAll = true, .prune = false}, *_index);
        if (!before) {
            _leftOut.clear();
            return refuse(before.error());
        }
        const HistoryRecord& current = before->current;
        _leftOut = current.leftOut;

        Vector<String> chosen(paths.begin(), paths.end());
        for (const String& path : chosen) {
            if (FindFile(target->files, path) == nullptr && FindFile(current.files, path) == nullptr && !IsCovered(target->leftOut, path) && !IsCovered(current.leftOut, path)) {
                return refuse(Format("'{}' is a file neither of the point nor of the project now", path));
            }
        }
        if (chosen.empty()) {
            chosen = FilesOf(*target, current);
        }
        std::sort(chosen.begin(), chosen.end());
        chosen.erase(std::unique(chosen.begin(), chosen.end()), chosen.end());

        const RestorePlan plan = PlanRestore(*target, current, chosen);
        if (auto checked = CheckPlan(_folder, history, plan, current); !checked) {
            return refuse(checked.error());
        }
        if (auto applied = ApplyPlan(_folder, history, plan); !applied) {
            return std::unexpected(Format("Restoring point {} stopped: {}. The files as they were are in point {}", number, applied.error(), current.number));
        }

        ProjectRestore restored{{}, plan.removes, plan.left, current.number};
        HashMap<String, String> makers;
        for (const HistoryFile& file : plan.writes) {
            restored.written.push_back(file.path);
            makers[file.path] = file.author;
        }
        if (auto after = CapturePoint(_folder, _limits, {.author = author, .label = label, .restored = &makers}, *_index)) {
            _leftOut = std::move(after->current.leftOut);
        } else {
            LOG_WARNING("[ProjectHistory] The restore is done, its point is not made: {}", after.error());
        }
        return restored;
    }

    std::expected<ProjectRestore, String> ProjectHistory::Preview(uint64_t number) const {
        const Path history = HistoryRoot(_folder);
        const auto target = _index->Read(number);
        if (!target) {
            return std::unexpected(target.error().message);
        }
        const auto numbers = ListNumbers(history);
        if (!numbers || numbers->empty()) {
            return std::unexpected(Format("Restore point {} has nothing to be compared with", number));
        }
        const auto newest = _index->Read(numbers->back());
        if (!newest) {
            return std::unexpected(newest.error().message);
        }
        RestorePlan plan = PlanRestore(*target, *newest, FilesOf(*target, *newest));
        ProjectRestore preview{{}, std::move(plan.removes), std::move(plan.left), numbers->back()};
        for (const HistoryFile& file : plan.writes) {
            preview.written.push_back(file.path);
        }
        return preview;
    }

    Optional<String> ProjectHistory::LastAuthorOf(StringView path) const {
        const Path history = HistoryRoot(_folder);
        const auto numbers = ListNumbers(history);
        if (!numbers || numbers->empty() || !IsRecordPath(path)) {
            return std::nullopt;
        }
        const auto newest = _index->Read(numbers->back());
        const HistoryFile* file = newest ? FindFile(newest->files, path) : nullptr;
        if (file == nullptr || file->author.empty()) {
            return std::nullopt;
        }
        const Path real = _folder / path;
        if (file->digest.empty()) {
            const Optional<FileInfo> info = GetFileInfo(real.View());
            const bool unmoved = info && info->size == file->size && info->modifyTimeNs == file->modifyTimeNs;
            return unmoved ? Optional<String>(file->author) : std::nullopt;
        }
        // Read, not told by its time: the answer may decide whether a file is replaced without asking
        Vector<uint8_t> piece;
        const auto content = HashFile(real, piece);
        return content && content->digest == file->digest ? Optional<String>(file->author) : std::nullopt;
    }

    Optional<ProjectFileCopy> ProjectHistory::FindCopy(StringView path) const {
        const Path history = HistoryRoot(_folder);
        const auto numbers = ListNumbers(history);
        if (!numbers || numbers->empty() || !IsRecordPath(path)) {
            return std::nullopt;
        }
        const auto newest = _index->Read(numbers->back());
        const HistoryFile* file = newest ? FindFile(newest->files, path) : nullptr;
        Vector<uint8_t> piece;
        if (file == nullptr || file->digest.empty() || !IsSoundObject(history, file->digest, piece)) {
            return std::nullopt;
        }
        const auto content = HashFile(_folder / path, piece);
        if (!content || content->digest != file->digest) {
            return std::nullopt;
        }
        return ProjectFileCopy{newest->number, file->author};
    }

}  // namespace BECore
