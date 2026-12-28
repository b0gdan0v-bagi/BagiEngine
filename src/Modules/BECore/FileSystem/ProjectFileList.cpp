#include "ProjectFileList.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        // The names the pack of `bagi-ci` leaves out, compared without case
        constexpr Array<StringView, 2> kLeftOutAtTop{"dist", kProjectBackupFolder};
        constexpr Array<StringView, 7> kLeftOut{".ds_store", "thumbs.db", "desktop.ini", "__pycache__", ".git", ".env", "settings.local.json"};
        constexpr Array<StringView, 2> kLeftOutPrefixes{"._", ".env."};

        constexpr uint32_t kMaxDepth = 64;
        /// Files and folders: the pack takes no more files than this
        constexpr size_t kMaxEntries = 200'000;

        struct PendingFolder {
            String path;
            uint32_t depth = 0;
        };

        bool IsLeftOut(StringView name, bool atTop) {
            const auto same = [name](StringView other) { return AsciiText::EqualsIgnoreCase(name, other); };
            const auto starts = [name](StringView prefix) { return AsciiText::StartsWithIgnoreCase(name, prefix); };
            return std::any_of(kLeftOut.begin(), kLeftOut.end(), same) || std::any_of(kLeftOutPrefixes.begin(), kLeftOutPrefixes.end(), starts) ||
                   (atTop && std::any_of(kLeftOutAtTop.begin(), kLeftOutAtTop.end(), same));
        }

    }  // namespace

    bool IsProjectFilePath(StringView path) {
        bool atTop = true;
        while (!path.empty()) {
            const size_t slash = path.find('/');
            if (IsLeftOut(path.substr(0, slash), atTop)) {
                return false;
            }
            path = slash == StringView::npos ? StringView() : path.substr(slash + 1);
            atTop = false;
        }
        return true;
    }

    std::expected<Vector<ProjectFileEntry>, String> ListProjectFiles(const Path& folder, const std::atomic<bool>* cancel, Vector<String>* unreadable) {
        Vector<ProjectFileEntry> files;
        Vector<PendingFolder> pending;
        pending.push_back({});
        size_t entries = 0;
        String error;
        while (!pending.empty()) {
            if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
                return std::unexpected(String(kProjectListingCancelled));
            }
            const PendingFolder current = std::move(pending.back());
            pending.pop_back();
            const Path listed = current.path.empty() ? folder : folder / current.path;
            const size_t filesBefore = files.size();
            const size_t pendingBefore = pending.size();
            const size_t unreadableBefore = unreadable != nullptr ? unreadable->size() : 0;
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
                } else if (unreadable != nullptr) {
                    unreadable->push_back(std::move(path));
                } else {
                    error = Format("'{}' of '{}' cannot be read as a file", path, folder.View());
                }
                return error.empty();
            });
            if (!error.empty()) {
                return std::unexpected(std::move(error));
            }
            if (!walked) {
                if (unreadable == nullptr || current.path.empty()) {
                    return std::unexpected(walked.error());
                }
                // A part of a folder is not the folder
                files.resize(filesBefore);
                pending.resize(pendingBefore);
                unreadable->resize(unreadableBefore);
                unreadable->push_back(current.path);
            }
        }
        std::sort(files.begin(), files.end(), [](const ProjectFileEntry& left, const ProjectFileEntry& right) { return left.path < right.path; });
        return files;
    }

}  // namespace BECore
