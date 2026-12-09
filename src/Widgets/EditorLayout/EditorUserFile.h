#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /**
     * @brief Reads the per-user JSON file of the editor at @p path into @p text and tapes it (the tape borrows @p text, so both stay with the caller)
     *
     * False for a missing file, silently, and for a file that cannot be read, does not parse or is no object, with one warning and @p unreadable set.
     * A UTF-8 byte order mark at the start is skipped. Never writes.
     */
    [[nodiscard]] bool ReadEditorJsonFile(const Path& path, String& text, JsonTape& tape, bool& unreadable);

    /**
     * @brief Call before @p path is replaced by @p replacement: a file with another text gets that text copied to `<path>.bak`
     *
     * Best effort: a copy that fails is a warning, and the caller writes all the same. False when the file holds @p replacement already, so
     * nothing is lost and the `.bak` stays as it is.
     */
    [[nodiscard]] bool KeepReplacedText(const Path& path, StringView replacement);

    /**
     * @brief Writes @p content atomically. A file the caller found @p unreadable is first moved to `<name>.bad` and the flag cleared, so the user's old text is not lost
     *
     * When that move fails, nothing is written, @p unreadable stays set and the error says why.
     *
     * With @p copyDue given and set, the text this write replaces is kept (KeepReplacedText), and the first write that changes the file clears the flag.
     */
    [[nodiscard]] std::expected<void, String> WriteEditorJsonFile(const Path& path, const JsonMemberMap& content, bool& unreadable, bool* copyDue = nullptr);

}  // namespace BECore
