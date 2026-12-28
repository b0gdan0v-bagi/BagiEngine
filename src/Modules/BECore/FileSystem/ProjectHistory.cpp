#include "ProjectHistory.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFileList.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/Sha256.h>
#include <chrono>

namespace BECore {

    namespace {

        constexpr StringView kObjectsFolder = "objects";
        constexpr StringView kPointsFolder = "points";
        constexpr StringView kPointExtension = ".json";
        /// The object being copied, before its digest names it
        constexpr StringView kIncomingObject = "incoming.tmp";
        constexpr StringView kIgnoreFile = ".gitignore";

        constexpr int64_t kRecordVersion = 1;
        constexpr size_t kDigestLength = 64;
        constexpr size_t kPieceBytes = 64 * 1024;
        constexpr size_t kPointsAlwaysKept = 2;

        struct HistoryFile {
            String path;
            uint64_t size = 0;
            int64_t modifyTimeNs = 0;
            /// The name of the copy in the objects; empty for a file too large to be copied
            String digest;
            /// Who made this content; empty when no client did
            String author;
        };

        struct HistoryRecord {
            uint64_t number = 0;
            int64_t timeMs = 0;
            String author;
            String label;
            /// In the order of the paths
            Vector<HistoryFile> files;
            Vector<String> added;
            Vector<String> changed;
            Vector<String> removed;
        };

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

        Path RecordPath(const Path& history, uint64_t number) {
            return history / kPointsFolder / "{:08}{}"_format(number, kPointExtension);
        }

        /// A path a record may name: a restore writes it below the project folder
        bool IsRecordPath(StringView path) {
#ifdef _WIN32
            if (path.find('\\') != StringView::npos) {
                return false;
            }
#endif
            return IsConfinedVirtualPath(path) && IsProjectFilePath(path);
        }

        /// It names a file of the store, so nothing but hex digits passes
        bool IsDigestName(StringView text) {
            return text.size() == kDigestLength && text.find_first_not_of("0123456789abcdef") == StringView::npos;
        }

        const HistoryFile* FindFile(const Vector<HistoryFile>& files, StringView path) {
            const auto found = std::lower_bound(files.begin(), files.end(), path, [](const HistoryFile& file, StringView name) { return StringView(file.path) < name; });
            return found != files.end() && StringView(found->path) == path ? &*found : nullptr;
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

        /// Copies the content of @p source into the objects, unless a sound copy is there
        std::expected<Content, String> StoreObject(const Path& history, const Path& source, Vector<uint8_t>& piece) {
            auto seen = HashFile(source, piece);
            if (!seen || (HasObject(history, seen->digest, seen->size) && IsSoundObject(history, seen->digest, piece))) {
                return seen;
            }
            const Path incoming = history / kObjectsFolder / kIncomingObject;
            auto out = File::Open(incoming.View(), FileMode::Write);
            if (!out) {
                return std::unexpected(std::move(out.error()));
            }
            auto copied = ReadPieces(source, piece, [&out](Span<const uint8_t> bytes) { return out->Write(bytes.data(), bytes.size()); });
            auto closed = out->Close();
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
            return copied;
        }

        /// The numbers of the points, the oldest first
        std::expected<Vector<uint64_t>, String> ListNumbers(const Path& history) {
            Vector<uint64_t> numbers;
            const Path points = history / kPointsFolder;
            if (!IsDirectory(points.View())) {
                return numbers;
            }
            const auto walked = WalkDirectory(points.View(), WalkMode::Folder, [&numbers](StringView name, FileKind kind) {
                if (kind == FileKind::File && name.ends_with(kPointExtension)) {
                    TextReader reader(name.substr(0, name.size() - kPointExtension.size()));
                    if (const Optional<uint64_t> number = reader.ReadInt<uint64_t>(); number && reader.AtEnd()) {
                        numbers.push_back(*number);
                    }
                }
                return true;
            });
            if (!walked) {
                return std::unexpected(walked.error());
            }
            std::sort(numbers.begin(), numbers.end());
            return numbers;
        }

        bool ReadPaths(JsonView root, StringView key, Vector<String>& out) {
            const Optional<JsonView> list = root.Find(key);
            if (!list || !list->IsArray()) {
                return false;
            }
            for (const JsonView item : list->Items()) {
                String path;
                if (!item.ReadText(path) || !IsRecordPath(path)) {
                    return false;
                }
                out.push_back(std::move(path));
            }
            return true;
        }

        bool ReadFiles(JsonView root, Vector<HistoryFile>& out) {
            const Optional<JsonView> list = root.Find("files");
            if (!list || !list->IsArray()) {
                return false;
            }
            for (const JsonView item : list->Items()) {
                Optional<String> path = GetParamString(item, "path");
                const Optional<int64_t> size = GetParamInt(item, "size");
                const Optional<int64_t> time = GetParamInt(item, "time");
                Optional<String> digest = GetParamString(item, "sha256");
                if (!path || !size || *size < 0 || !time || !digest || !IsRecordPath(*path) || !(digest->empty() || IsDigestName(*digest))) {
                    return false;
                }
                HistoryFile file{std::move(*path), static_cast<uint64_t>(*size), *time, std::move(*digest), {}};
                if (Optional<String> author = GetParamString(item, "author")) {
                    file.author = std::move(*author);
                }
                if (!out.empty() && !(out.back().path < file.path)) {
                    return false;
                }
                out.push_back(std::move(file));
            }
            return true;
        }

        std::expected<HistoryRecord, String> ReadRecord(const Path& history, uint64_t number) {
            const auto refuse = [number](StringView why) { return std::unexpected(Format("Restore point {} cannot be read: {}", number, why)); };
            const auto text = ReadTextFile(RecordPath(history, number).View(), ReaderLimits::kMaxJsonDocumentBytes);
            if (!text) {
                return refuse(text.error());
            }
            JsonTape tape;
            if (!tape.Parse(*text)) {
                return refuse("its record is damaged");
            }
            const JsonView root(tape, 0);
            if (GetParamInt(root, "version") != Optional<int64_t>(kRecordVersion)) {
                return refuse("its record is of another version");
            }
            const Optional<int64_t> time = GetParamInt(root, "time");
            Optional<String> author = GetParamString(root, "author");
            Optional<String> label = GetParamString(root, "label");
            HistoryRecord record;
            record.number = number;
            if (!time || !author || !label || !ReadFiles(root, record.files) || !ReadPaths(root, "added", record.added) || !ReadPaths(root, "changed", record.changed) ||
                !ReadPaths(root, "removed", record.removed)) {
                return refuse("its record lacks a member, or names a path that is not a file of the project");
            }
            record.timeMs = *time;
            record.author = std::move(*author);
            record.label = std::move(*label);
            return record;
        }

        std::expected<void, String> WriteRecord(const Path& history, const HistoryRecord& record) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member("version", kRecordVersion);
            writer.Member("time", record.timeMs);
            writer.Member("author", record.author);
            writer.Member("label", record.label);
            writer.Key("files");
            writer.BeginArray();
            for (const HistoryFile& file : record.files) {
                writer.BeginObject();
                writer.Member("path", file.path);
                writer.Member("size", file.size);
                writer.Member("time", file.modifyTimeNs);
                writer.Member("sha256", file.digest);
                if (!file.author.empty()) {
                    writer.Member("author", file.author);
                }
                writer.EndObject();
            }
            writer.EndArray();
            const auto list = [&writer](StringView key, const Vector<String>& paths) {
                writer.Key(key);
                writer.BeginArray();
                for (const String& path : paths) {
                    writer.Value(StringView(path));
                }
                writer.EndArray();
            };
            list("added", record.added);
            list("changed", record.changed);
            list("removed", record.removed);
            writer.EndObject();
            // No disk sync: a point is made around every call of a client, and a record a power loss damaged is refused when read
            return WriteFileAtomically(RecordPath(history, record.number).View(), text, WriteDurability::Flushed);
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
        void Prune(const Path& history, const ProjectHistoryLimits& limits) {
            const auto numbers = ListNumbers(history);
            if (!numbers) {
                LOG_WARNING("[ProjectHistory] {}", numbers.error());
                return;
            }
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
            if (numbers->size() <= limits.maxPoints && stored <= limits.maxStoreBytes) {
                return;
            }

            HashSet<String> used;
            uint64_t bytes = 0;
            size_t kept = 0;
            bool allRead = true;
            while (kept < numbers->size()) {
                const auto record = ReadRecord(history, (*numbers)[numbers->size() - 1 - kept]);
                HashMap<String, uint64_t> fresh;
                uint64_t added = 0;
                if (record) {
                    for (const HistoryFile& file : record->files) {
                        if (!file.digest.empty() && used.find(file.digest) == used.end() && fresh.emplace(file.digest, file.size).second) {
                            added += file.size;
                        }
                    }
                }
                if (kept >= kPointsAlwaysKept && (kept >= limits.maxPoints || bytes + added > limits.maxStoreBytes)) {
                    break;
                }
                for (const auto& [digest, size] : fresh) {
                    used.insert(digest);
                }
                bytes += added;
                allRead = allRead && record.has_value();
                ++kept;
            }

            // The oldest first, so that a stop in the middle leaves the newer ones whole
            for (size_t index = 0; index + kept < numbers->size(); ++index) {
                if (const auto removed = RemoveFile(RecordPath(history, (*numbers)[index]).View()); !removed) {
                    LOG_WARNING("[ProjectHistory] {}", removed.error());
                    return;
                }
            }
            // A record that does not read may be a newer editor's: what it names is not known, so nothing is removed
            if (!allRead) {
                return;
            }
            for (const String& name : objects) {
                if (used.find(name) == used.end()) {
                    if (const auto removed = RemoveFile((folder / name).View()); !removed) {
                        LOG_WARNING("[ProjectHistory] {}", removed.error());
                    }
                }
            }
        }

        std::expected<Captured, String> CapturePoint(const Path& folder, const ProjectHistoryLimits& limits, const CaptureRequest& request) {
            const Path history = HistoryRoot(folder);
            if (auto prepared = PrepareStore(history); !prepared) {
                return std::unexpected(std::move(prepared.error()));
            }
            const auto numbers = ListNumbers(history);
            if (!numbers) {
                return std::unexpected(numbers.error());
            }
            Optional<HistoryRecord> newest;
            for (size_t index = numbers->size(); index > 0 && !newest; --index) {
                if (auto record = ReadRecord(history, (*numbers)[index - 1])) {
                    newest = std::move(*record);
                } else {
                    LOG_WARNING("[ProjectHistory] {}", record.error());
                }
            }
            const auto listed = ListProjectFiles(folder);
            if (!listed) {
                return std::unexpected(listed.error());
            }

            Captured captured;
            HistoryRecord& current = captured.current;
            Vector<uint8_t> piece;
            for (const ProjectFileEntry& entry : *listed) {
                if (!IsRecordPath(entry.path)) {
                    return std::unexpected(Format("'{}' has a name the history cannot keep", entry.path));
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
                    file.digest = std::move(content->digest);
                    file.size = content->size;
                    same = old != nullptr && old->digest == file.digest;
                }

                if (same) {
                    file.author = old->author;
                } else {
                    file.author = restored != nullptr ? *restored : String(request.author);
                    if (newest) {
                        (old != nullptr ? current.changed : current.added).push_back(file.path);
                    }
                }
                current.files.push_back(std::move(file));
            }

            if (newest) {
                for (const HistoryFile& old : newest->files) {
                    if (FindFile(current.files, old.path) != nullptr) {
                        continue;
                    }
                    current.removed.push_back(old.path);
                    // A moved file: the content stays its maker's. A restore brings each file's maker with it
                    if (request.restored != nullptr) {
                        continue;
                    }
                    for (HistoryFile& file : current.files) {
                        if (!old.digest.empty() && file.digest == old.digest && FindFile(newest->files, file.path) == nullptr) {
                            file.author = old.author;
                        }
                    }
                }
                if (current.added.empty() && current.changed.empty() && current.removed.empty()) {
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
                Prune(history, limits);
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

        /// Every file either of the two records names, sorted, each once
        Vector<String> FilesOf(const HistoryRecord& target, const HistoryRecord& current) {
            Vector<String> paths;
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
                if (FindFile(current.files, temp) != nullptr && removes.find(temp) == removes.end()) {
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

        ProjectPoint ToPoint(HistoryRecord&& record) {
            ProjectPoint point{record.number, record.timeMs, std::move(record.author), std::move(record.label), std::move(record.added), std::move(record.changed), std::move(record.removed), {}};
            for (HistoryFile& file : record.files) {
                if (file.digest.empty()) {
                    point.notKept.push_back(std::move(file.path));
                }
            }
            return point;
        }

    }  // namespace

    ProjectHistory::ProjectHistory(Path folder, ProjectHistoryLimits limits) : _folder(std::move(folder)), _limits(limits) {}

    std::expected<Optional<uint64_t>, String> ProjectHistory::Capture(StringView author, StringView label) {
        const auto captured = CapturePoint(_folder, _limits, {author, label});
        if (!captured) {
            return std::unexpected(captured.error());
        }
        return captured->made ? Optional<uint64_t>(captured->current.number) : Optional<uint64_t>();
    }

    std::expected<Vector<ProjectPoint>, String> ProjectHistory::Points() const {
        const Path history = HistoryRoot(_folder);
        const auto numbers = ListNumbers(history);
        if (!numbers) {
            return std::unexpected(numbers.error());
        }
        Vector<ProjectPoint> points;
        points.reserve(numbers->size());
        for (size_t index = numbers->size(); index > 0; --index) {
            if (auto record = ReadRecord(history, (*numbers)[index - 1])) {
                points.push_back(ToPoint(std::move(*record)));
            } else {
                LOG_WARNING("[ProjectHistory] {}", record.error());
            }
        }
        return points;
    }

    std::expected<ProjectPoint, String> ProjectHistory::Point(uint64_t number) const {
        const Path history = HistoryRoot(_folder);
        auto record = ReadRecord(history, number);
        if (!record) {
            return std::unexpected(std::move(record.error()));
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
        const auto target = ReadRecord(history, number);
        if (!target) {
            return std::unexpected(target.error());
        }
        const auto refuse = [number](StringView why) { return std::unexpected(Format("Nothing was restored from point {}: {}", number, why)); };
        for (const String& path : paths) {
            if (!IsRecordPath(path)) {
                return refuse(Format("'{}' is not a file of the project", path));
            }
        }

        // No author: what changed since the newest point is not the work of who restores. Nothing is pruned, the point restored from may be old
        const String beforeLabel = Format("Before restoring point {}", number);
        const auto before = CapturePoint(_folder, _limits, {.author = {}, .label = beforeLabel, .readAll = true, .prune = false});
        if (!before) {
            return refuse(before.error());
        }
        const HistoryRecord& current = before->current;

        Vector<String> chosen(paths.begin(), paths.end());
        for (const String& path : chosen) {
            if (FindFile(target->files, path) == nullptr && FindFile(current.files, path) == nullptr) {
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
        if (const auto after = CapturePoint(_folder, _limits, {.author = author, .label = label, .restored = &makers}); !after) {
            LOG_WARNING("[ProjectHistory] The restore is done, its point is not made: {}", after.error());
        }
        return restored;
    }

    std::expected<ProjectRestore, String> ProjectHistory::Preview(uint64_t number) const {
        const Path history = HistoryRoot(_folder);
        const auto target = ReadRecord(history, number);
        if (!target) {
            return std::unexpected(target.error());
        }
        const auto numbers = ListNumbers(history);
        if (!numbers || numbers->empty()) {
            return std::unexpected(Format("Restore point {} has nothing to be compared with", number));
        }
        const auto newest = ReadRecord(history, numbers->back());
        if (!newest) {
            return std::unexpected(newest.error());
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
        const auto newest = ReadRecord(history, numbers->back());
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
        const auto newest = ReadRecord(history, numbers->back());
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
