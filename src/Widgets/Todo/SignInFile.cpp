#include "SignInFile.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <Widgets/EditorLayout/UserFile.h>

namespace BECore {

    namespace {

        constexpr int kWriteIndent = 2;

    }  // namespace

    std::expected<Optional<String>, String> ReadSignInFile(const Path& userDirectory, StringView fileName, size_t maxBytes) {
        if (userDirectory.Empty()) {
            return Optional<String>();
        }
        const Path file = userDirectory / fileName;
        UserFileRead read = ReadUserFile(file, maxBytes);
        if (read.state == UserFileState::Absent) {
            return Optional<String>();
        }
        if (read.state != UserFileState::Text) {
            return std::unexpected(Format("{} cannot be read", fileName));
        }
        if (!IsPrivateFile(file.View())) {
            return std::unexpected(Format("{} can be read by other users: make it readable by you alone (chmod 600), or sign in again", fileName));
        }
        return Optional<String>(std::move(read.text));
    }

    std::expected<void, String> CheckSignInToken(StringView token, StringView fileName) {
        if (!IsTodoHeaderToken(token)) {
            return std::unexpected(Format("{}: the token is empty, too long or has a character a request cannot carry", fileName));
        }
        return {};
    }

    std::expected<SignInKeys, String> ReadSignInKeys(JsonView root, StringView fileName, SignInAddressRule rule) {
        const Optional<String> url = GetParamString(root, "url");
        if (!url) {
            return std::unexpected(Format("{}: `url` is missing or no text", fileName));
        }
        auto address = rule(*url);
        if (!address) {
            return std::unexpected(Format("{}: {}", fileName, address.error()));
        }
        Optional<String> token = GetParamString(root, "token");
        if (!token) {
            return std::unexpected(Format("{}: `token` is missing or no text", fileName));
        }
        if (auto checked = CheckSignInToken(*token, fileName); !checked) {
            return std::unexpected(std::move(checked.error()));
        }
        return SignInKeys{std::move(*address), TodoSecret(std::move(*token))};
    }

    std::expected<void, String> WriteSignInFile(const Path& userDirectory, StringView fileName, JsonMemberMap members, StringView url, const TodoSecret& token) {
        members.SetWith("url", [&](JsonWriter& writer) { writer.Value(url); });
        members.SetWith("token", [&](JsonWriter& writer) { writer.Value(StringView(token.Reveal())); });
        String text;
        JsonWriter writer(text, kWriteIndent);
        members.Write(writer);
        text += '\n';
        const Path file = userDirectory / fileName;
        return WritePrivateFile(file.View(), text);
    }

}  // namespace BECore
