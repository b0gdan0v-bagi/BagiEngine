#include "SentProject.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/Sha256.h>

namespace BECore {

    namespace {

        // The names the pack of `bagi-ci` leaves out, compared without case
        constexpr Array<StringView, 2> kLeftOutAtTop{"dist", kProjectBackupFolder};
        constexpr Array<StringView, 7> kLeftOut{".ds_store", "thumbs.db", "desktop.ini", "__pycache__", ".git", ".env", "settings.local.json"};
        constexpr Array<StringView, 2> kLeftOutPrefixes{"._", ".env."};

        constexpr uint32_t kMaxDepth = 64;
        /// Files and folders: the pack takes no more files than this
        constexpr size_t kMaxEntries = 200'000;
        constexpr size_t kPieceBytes = 64 * 1024;
        constexpr size_t kMaxRecordBytes = 64 * 1024;
        constexpr int kRecordIndent = 2;
        constexpr StringView kCancelled = "cancelled";

        struct ListedFile {
            /// Below the project folder, `/` between the names
            String path;
            uint64_t size = 0;
            int64_t modifyTimeNs = 0;
        };

        struct PendingFolder {
            String path;
            uint32_t depth = 0;
        };

        bool IsCancelled(const std::atomic<bool>* cancel) {
            return cancel != nullptr && cancel->load(std::memory_order_relaxed);
        }

        bool IsLeftOut(StringView name, bool atTop) {
            const auto same = [name](StringView other) { return AsciiText::EqualsIgnoreCase(name, other); };
            const auto starts = [name](StringView prefix) { return AsciiText::StartsWithIgnoreCase(name, prefix); };
            return std::any_of(kLeftOut.begin(), kLeftOut.end(), same) || std::any_of(kLeftOutPrefixes.begin(), kLeftOutPrefixes.end(), starts) ||
                   (atTop && std::any_of(kLeftOutAtTop.begin(), kLeftOutAtTop.end(), same));
        }

        /// The files of @p folder a send takes, in the order of their paths
        std::expected<Vector<ListedFile>, String> ListFiles(const Path& folder, const std::atomic<bool>* cancel) {
            Vector<ListedFile> files;
            Vector<PendingFolder> pending;
            pending.push_back({});
            size_t entries = 0;
            String error;
            while (!pending.empty()) {
                if (IsCancelled(cancel)) {
                    return std::unexpected(String(kCancelled));
                }
                const PendingFolder current = std::move(pending.back());
                pending.pop_back();
                const Path listed = current.path.empty() ? folder : folder / current.path;
                // One folder at a time: the walk of a whole tree does not enter a linked folder
                const auto walked = WalkDirectory(listed.View(), WalkMode::Folder, [&](StringView name, FileKind kind) {
                    if (IsLeftOut(name, current.path.empty())) {
                        return true;
                    }
                    String path = current.path.empty() ? String(name) : Format("{}/{}", current.path, name);
                    if (++entries > kMaxEntries || (kind == FileKind::Directory && current.depth >= kMaxDepth)) {
                        error = Format("'{}' is too deep or has too many files", folder.View());
                    } else if (kind == FileKind::Directory) {
                        pending.push_back({std::move(path), current.depth + 1});
                    } else if (const Optional<FileInfo> info = GetFileInfo((folder / path).View()); info && info->kind == FileKind::File) {
                        files.push_back({std::move(path), info->size, info->modifyTimeNs});
                    } else {
                        error = Format("'{}' of '{}' cannot be read as a file", path, folder.View());
                    }
                    return error.empty();
                });
                if (!walked) {
                    return std::unexpected(walked.error());
                }
                if (!error.empty()) {
                    return std::unexpected(std::move(error));
                }
            }
            std::sort(files.begin(), files.end(), [](const ListedFile& left, const ListedFile& right) { return left.path < right.path; });
            return files;
        }

        /// The NUL after each part keeps two lists of files from giving the same bytes
        void AddPart(Sha256Hasher& hasher, StringView part) {
            constexpr uint8_t kEnd = 0;
            hasher.Update({reinterpret_cast<const uint8_t*>(part.data()), part.size()});
            hasher.Update({&kEnd, 1});
        }

        String ToHex(const Sha256Digest& digest) {
            String text;
            text.reserve(digest.size() * 2);
            for (const uint8_t byte : digest) {
                text += "{:02x}"_format(byte);
            }
            return text;
        }

        String StampOf(const Vector<ListedFile>& files) {
            Sha256Hasher stamp;
            for (const ListedFile& file : files) {
                AddPart(stamp, file.path);
                AddPart(stamp, "{}"_format(file.size));
                AddPart(stamp, "{}"_format(file.modifyTimeNs));
            }
            return ToHex(stamp.Finish());
        }

        /// Puts the path, size and content digest of @p file into @p fingerprint; @p piece is the buffer it is read into
        std::expected<void, String> AddFile(Sha256Hasher& fingerprint, const Path& folder, const String& file, Vector<uint8_t>& piece, const std::atomic<bool>* cancel) {
            const Path real = folder / file;
            auto opened = File::Open(real.View(), FileMode::Read);
            if (!opened) {
                return std::unexpected(std::move(opened.error()));
            }
            Sha256Hasher content;
            uint64_t size = 0;
            size_t read = 0;
            do {
                if (IsCancelled(cancel)) {
                    return std::unexpected(String(kCancelled));
                }
                const auto got = opened->Read(piece.data(), piece.size());
                if (!got) {
                    return std::unexpected(Format("'{}': {}", real.View(), got.error()));
                }
                read = *got;
                content.Update({piece.data(), read});
                size += read;
            } while (read == piece.size());

            const Sha256Digest digest = content.Finish();
            AddPart(fingerprint, file);
            AddPart(fingerprint, "{}"_format(size));
            fingerprint.Update({digest.data(), digest.size()});
            return {};
        }

        Path RecordFile(const Path& folder) {
            return folder / kProjectBackupFolder / kProjectBuildRecordFile;
        }

    }  // namespace

    std::expected<ProjectFiles, String> HashProjectFiles(const Path& folder, const std::atomic<bool>* cancel) {
        const auto listed = ListFiles(folder, cancel);
        if (!listed) {
            return std::unexpected(listed.error());
        }
        Vector<uint8_t> piece(kPieceBytes);
        Sha256Hasher fingerprint;
        for (const ListedFile& file : *listed) {
            if (auto added = AddFile(fingerprint, folder, file.path, piece, cancel); !added) {
                return std::unexpected(std::move(added.error()));
            }
        }
        // The stamp of before the reading: a file written meanwhile has another one, and is read again
        return ProjectFiles{ToHex(fingerprint.Finish()), StampOf(*listed)};
    }

    std::expected<String, String> StampProjectFiles(const Path& folder, const std::atomic<bool>* cancel) {
        const auto listed = ListFiles(folder, cancel);
        if (!listed) {
            return std::unexpected(listed.error());
        }
        return StampOf(*listed);
    }

    Optional<ProjectBuildRecord> ReadProjectBuildRecord(const Path& folder) {
        const auto text = ReadTextFile(RecordFile(folder).View(), kMaxRecordBytes);
        if (!text) {
            return std::nullopt;
        }
        JsonTape tape;
        if (!tape.Parse(*text)) {
            return std::nullopt;
        }
        const JsonView root(tape, 0);
        Optional<String> project = GetParamString(root, "project");
        const Optional<int64_t> build = GetParamInt(root, "build");
        Optional<String> sha256 = GetParamString(root, "sha256");
        Optional<String> machine = GetParamString(root, "machine");
        Optional<String> madeAt = GetParamString(root, "madeAt");
        Optional<String> files = GetParamString(root, "files");
        Optional<String> stamp = GetParamString(root, "stamp");
        if (!project || project->empty() || !build || !sha256 || !machine || !madeAt || !files || !stamp) {
            return std::nullopt;
        }
        return ProjectBuildRecord{std::move(*project), *build, std::move(*sha256), std::move(*machine), std::move(*madeAt), std::move(*files), std::move(*stamp)};
    }

    std::expected<void, String> WriteProjectBuildRecord(const Path& folder, const ProjectBuildRecord& record) {
        const Path file = RecordFile(folder);
        JsonMemberMap members;
        // The keys of a newer editor stay
        if (const auto old = ReadTextFile(file.View(), kMaxRecordBytes)) {
            JsonTape tape;
            if (tape.Parse(*old)) {
                members.Assign(JsonView(tape, 0), {});
            }
        }
        const auto set = [&members](StringView key, StringView value) { members.SetWith(key, [value](JsonWriter& writer) { writer.Value(value); }); };
        set("project", record.project);
        members.SetWith("build", [&record](JsonWriter& writer) { writer.Value(record.build); });
        set("sha256", record.sha256);
        set("machine", record.machine);
        set("madeAt", record.madeAt);
        set("files", record.files);
        set("stamp", record.stamp);

        String text;
        JsonWriter writer(text, kRecordIndent);
        members.Write(writer);
        text += '\n';
        return WriteFileAtomically(file.View(), text);
    }

}  // namespace BECore
