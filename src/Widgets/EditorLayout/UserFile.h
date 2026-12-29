#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /**
     * A file of the person that the editor reads and writes over again. The contract of every one of them:
     * - absent: there is nothing to lose;
     * - not readable now (another program holds it, no rights): never renamed, replaced or counted as empty; a write is refused with a reason and
     *   the file is read again later;
     * - broken: moved to a `.bad` name no file has yet before it is replaced, and a move that fails refuses the write.
     */
    CORE_ENUM(UserFileState, uint8_t, Absent, Unreadable, Broken, Text)

    /// A bigger file is none the editor wrote
    inline constexpr size_t kMaxUserFileBytes = size_t{16} * 1024 * 1024;
    /// The `.bad` copies of one file that are kept; with all of them taken the next move is refused
    inline constexpr int kMaxBadCopies = 100;

    struct UserFileRead {
        UserFileState state = UserFileState::Absent;
        /// Of `Text` only, without a UTF-8 byte order mark (Notepad writes one)
        String text;
        /// A sentence that names the file, of `Unreadable` and `Broken`
        String error;
    };

    /// Reads the file at @p path. `Absent` only when its folder holds no such name: a file that is there and cannot be looked at is `Unreadable`.
    /// `Broken` here is a file over @p maxBytes; a text that does not parse is for the caller to call broken
    [[nodiscard]] UserFileRead ReadUserFile(const Path& path, size_t maxBytes = kMaxUserFileBytes);

    /// The name of the @p number th copy next to @p file, from 1: `.bad`, `.bad.2`, ...
    [[nodiscard]] Path BadCopyPath(const Path& file, int number);

    /// The first copy name next to @p file that no file or folder has; the error is a sentence
    [[nodiscard]] std::expected<Path, String> FindFreeBadPath(const Path& file);

    /// Renames the broken @p file to FindFreeBadPath() and returns that name. On an error, a sentence, the file stays where it is
    [[nodiscard]] std::expected<Path, String> MoveUserFileAside(const Path& file);

    struct UserFileCopy {
        Path path;
        /// False when a copy of the same text was there already
        bool written = false;
    };

    /// A `.bad` copy of @p file that holds @p text, for a file that stays in use although parts of it cannot be read: a copy that holds the text
    /// already, so that reading the file again and again makes no more of them, else a new one at the first free name, readable by the user alone
    [[nodiscard]] std::expected<UserFileCopy, String> KeepUserFileCopy(const Path& file, StringView text);

    /**
     * @brief When the owner of user files tries again what it could not read or write, and what the person is told of it
     *
     * A trouble starts at a try that fails and ends at Succeed. The person gets one toast for it, however many tries fail. The owner makes the tries
     * itself, at the time points it passes in, and calls Update in every frame it lives. Such a try asks for a file's lock with
     * kEditorFileLockRetryWaitMs.
     */
    class UserFileRetry {
    public:
        using Clock = std::chrono::steady_clock;
        /// Between a failed try and the next one
        static constexpr Clock::duration kWait = std::chrono::seconds(2);

        /// A try at @p now to read or write the file named @p fileName failed; the toast of a trouble names that of its first try
        void Fail(StringView fileName, Clock::time_point now);
        /// Nothing is left to read or write; a toast not raised yet is dropped
        void Succeed();

        [[nodiscard]] bool IsPending() const {
            return _pending;
        }
        [[nodiscard]] bool IsDue(Clock::time_point now) const {
            return _pending && now >= _next;
        }

        /// Raises the toast of a new trouble and asks for the frame of the next try. The toast waits for this call, since a file read while the editor
        /// starts is read before the toasts listen
        void Update();

    private:
        String _untold;  // the file name of a toast not raised yet
        Clock::time_point _next;
        bool _pending = false;
    };

}  // namespace BECore
