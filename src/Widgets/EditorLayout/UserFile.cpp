#include "UserFile.h"

#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    namespace {

        constexpr StringView kBadSuffix = ".bad";
        constexpr StringView kUtf8Bom = "\xEF\xBB\xBF";

        /// GetFileInfo answers nothing both for a missing path and for one that cannot be looked at, so the folder is asked for the name
        bool IsAbsent(const Path& path) {
            if (GetFileInfo(path.View())) {
                return false;
            }
            const StringView name = PathFilename(path.View());
            const StringView parent = PathParent(path.View());
            const Path folder(parent.empty() ? StringView(".") : parent);
            bool listed = false;
            const auto walked = WalkDirectory(folder.View(), WalkMode::Folder, [&listed, name](StringView entry, FileKind) {
                listed = entry == name;
                return !listed;
            });
            if (walked) {
                return !listed;
            }
            // The folder gives no list: the name is not in it when it is a file, or absent itself
            if (const Optional<FileInfo> info = GetFileInfo(folder.View())) {
                return info->kind != FileKind::Directory;
            }
            return !parent.empty() && parent != path.View() && IsAbsent(folder);
        }

        bool IsOverBound(const Path& path, size_t maxBytes) {
            const Optional<FileInfo> info = GetFileInfo(path.View());
            if (!info || info->kind != FileKind::File) {
                return false;
            }
            const std::expected<File, String> file = File::Open(path.View(), FileMode::Read);
            if (!file) {
                return false;
            }
            const std::expected<uint64_t, String> size = file->Size();
            return size && *size > maxBytes;
        }

    }  // namespace

    UserFileRead ReadUserFile(const Path& path, size_t maxBytes) {
        UserFileRead result;
        if (IsAbsent(path)) {
            return result;
        }
        std::expected<String, String> read = ReadTextFile(path.View(), maxBytes);
        if (!read) {
            result.state = IsOverBound(path, maxBytes) ? UserFileState::Broken : UserFileState::Unreadable;
            result.error = std::move(read.error());
            return result;
        }
        result.state = UserFileState::Text;
        result.text = std::move(*read);
        if (StringView(result.text).starts_with(kUtf8Bom)) {
            result.text.erase(0, kUtf8Bom.size());
        }
        return result;
    }

    Path BadCopyPath(const Path& file, int number) {
        return Path(number == 1 ? Format("{}{}", file.View(), kBadSuffix) : Format("{}{}.{}", file.View(), kBadSuffix, number));
    }

    std::expected<Path, String> FindFreeBadPath(const Path& file) {
        for (int number = 1; number <= kMaxBadCopies; ++number) {
            Path candidate = BadCopyPath(file, number);
            // A rename replaces its target, so a name is free only when nothing at all is there
            if (IsAbsent(candidate)) {
                return candidate;
            }
        }
        return std::unexpected(Format("{} cannot be put aside: {} copies of it are kept already; remove the old ones", PathFilename(file.View()), kMaxBadCopies));
    }

    std::expected<Path, String> MoveUserFileAside(const Path& file) {
        std::expected<Path, String> target = FindFreeBadPath(file);
        if (!target) {
            return target;
        }
        if (const std::expected<void, String> moved = RenameFile(file.View(), target->View()); !moved) {
            return std::unexpected(Format("'{}' could not be put aside, so it is left as it is: {}", file.View(), moved.error()));
        }
        return target;
    }

    std::expected<UserFileCopy, String> KeepUserFileCopy(const Path& file, StringView text) {
        for (int number = 1; number <= kMaxBadCopies; ++number) {
            Path candidate = BadCopyPath(file, number);
            if (IsAbsent(candidate)) {
                break;
            }
            if (const std::expected<String, String> held = ReadTextFile(candidate.View(), kMaxUserFileBytes); held && StringView(*held) == text) {
                return UserFileCopy{std::move(candidate), false};
            }
        }
        std::expected<Path, String> target = FindFreeBadPath(file);
        if (!target) {
            return std::unexpected(std::move(target.error()));
        }
        if (const std::expected<void, String> written = WritePrivateFile(target->View(), text); !written) {
            return std::unexpected(written.error());
        }
        return UserFileCopy{std::move(*target), true};
    }

    void UserFileRetry::Fail(StringView fileName, Clock::time_point now) {
        if (!_pending) {
            _untold = fileName;
            _pending = true;
        }
        _next = now + kWait;
    }

    void UserFileRetry::Succeed() {
        _untold.clear();
        _pending = false;
    }

    void UserFileRetry::Update() {
        if (!_pending) {
            return;
        }
        if (!_untold.empty()) {
            EditorToastEvent::Emit(ToastLevel::Warning, Format("{} cannot be read or saved now; what you change is kept and the editor tries again", _untold));
            _untold.clear();
        }
        CoreManager::GetFrameDemand().WakeAt(_next);
    }

}  // namespace BECore
