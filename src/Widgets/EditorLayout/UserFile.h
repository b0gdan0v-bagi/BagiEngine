#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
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

}  // namespace BECore
