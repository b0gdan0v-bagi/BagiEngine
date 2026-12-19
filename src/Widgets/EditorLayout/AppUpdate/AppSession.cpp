#include "AppSession.h"

#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <Widgets/EditorLayout/EditorSettings.h>

namespace BECore {

    namespace {

        constexpr StringView kSessionFileName = "UpdateSession.txt";
        /// The origin and the cookie are short; a larger file is not this one
        constexpr size_t kMaxSessionBytes = 16 * 1024;

        bool IsOneLine(StringView text) {
            return !text.empty() && text.find_first_of("\r\n") == StringView::npos;
        }

    }  // namespace

    Path AppSessionFile() {
        const Path folder = EditorUserDirectory();
        return folder.Empty() ? Path() : folder / kSessionFileName;
    }

    std::expected<void, String> SaveAppSession(const Path& file, StringView origin, StringView cookie) {
        if (file.Empty()) {
            return std::unexpected(String("there is no folder to keep the session in"));
        }
        if (!IsOneLine(origin) || !IsOneLine(cookie)) {
            return std::unexpected(String("the session is not two lines of text"));
        }
        return WritePrivateFile(file.View(), Format("{}\n{}\n", origin, cookie));
    }

    Optional<String> LoadAppSession(const Path& file, StringView origin) {
        if (file.Empty() || !GetFileInfo(file.View())) {
            return std::nullopt;
        }
        if (!IsPrivateFile(file.View())) {
            LOG_WARNING("Editor: '{}' can be read by others, so its session is not used", file.View());
            return std::nullopt;
        }
        const auto text = ReadTextFile(file.View(), kMaxSessionBytes);
        if (!text) {
            LOG_WARNING("Editor: {}", text.error());
            return std::nullopt;
        }
        TextReader reader(*text);
        const Optional<StringView> owner = reader.ReadLine();
        const Optional<StringView> cookie = reader.ReadLine();
        if (!owner || !cookie || *owner != origin || cookie->empty()) {
            return std::nullopt;
        }
        return String(cookie->data(), cookie->size());
    }

    void RemoveAppSession(const Path& file) {
        if (file.Empty() || !GetFileInfo(file.View())) {
            return;
        }
        if (const auto removed = RemoveFile(file.View()); !removed) {
            LOG_WARNING("Editor: the session stays: {}", removed.error());
        }
    }

}  // namespace BECore
