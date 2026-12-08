#include "EditorUserFile.h"

#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>

namespace BECore {

    namespace {

        constexpr int kJsonIndent = 2;
        constexpr StringView kBadFileSuffix = ".bad";
        constexpr StringView kReplacedFileSuffix = ".bak";
        // A UTF-8 byte order mark that Notepad writes: the tape refuses it, and a file the user edited by hand must not be moved to `.bad` for it
        constexpr StringView kUtf8Bom = "\xEF\xBB\xBF";

    }  // namespace

    bool ReadEditorJsonFile(const Path& path, String& text, JsonTape& tape, bool& unreadable) {
        unreadable = false;
        if (!GetFileInfo(path)) {
            return false;
        }
        unreadable = true;
        std::expected<String, String> read = ReadTextFile(path);
        if (!read) {
            LOG_WARNING("Editor settings: {}; using the defaults", read.error());
            return false;
        }
        text = std::move(*read);
        StringView body(text.data(), text.size());
        if (body.starts_with(kUtf8Bom)) {
            body.remove_prefix(kUtf8Bom.size());
        }
        if (!tape.Parse(body) || !JsonView(tape, 0).IsObject()) {
            LOG_WARNING("Editor settings: '{}' is not a JSON object; using the defaults", path.View());
            return false;
        }
        unreadable = false;
        return true;
    }

    bool KeepReplacedText(const Path& path, StringView replacement) {
        if (!GetFileInfo(path)) {
            return true;
        }
        const std::expected<String, String> old = ReadTextFile(path);
        if (old && StringView(*old) == replacement) {
            return false;
        }
        const Path copy(Format("{}{}", path.View(), kReplacedFileSuffix));
        const std::expected<void, String> kept = old ? WriteFileAtomically(copy, StringView(*old)) : std::unexpected(old.error());
        if (!kept) {
            LOG_WARNING("Editor settings: no copy of '{}' as it was: {}", path.View(), kept.error());
        }
        return true;
    }

    std::expected<void, String> WriteEditorJsonFile(const Path& path, const JsonMemberMap& content, bool& unreadable, bool* copyDue) {
        // Moved aside once: the next write replaces a file the editor wrote itself
        if (unreadable) {
            const Path backup(Format("{}{}", path.View(), kBadFileSuffix));
            if (GetFileInfo(path)) {
                if (const std::expected<void, String> moved = RenameFile(path, backup); !moved) {
                    return std::unexpected(Format("The unreadable '{}' is not replaced: {}", path.View(), moved.error()));
                }
                LOG_WARNING("Editor settings: the unreadable '{}' was kept as '{}'", path.View(), backup.View());
            }
            unreadable = false;
        }

        String text;
        JsonWriter writer(text, kJsonIndent);
        content.Write(writer);
        text.push_back('\n');
        const bool changes = copyDue != nullptr && *copyDue && KeepReplacedText(path, text);
        std::expected<void, String> written = WriteFileAtomically(path, text);
        if (written && changes) {
            *copyDue = false;
        }
        return written;
    }

}  // namespace BECore
