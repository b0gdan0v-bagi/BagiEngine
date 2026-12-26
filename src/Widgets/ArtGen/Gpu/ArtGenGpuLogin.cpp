#include "ArtGenGpuLogin.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <Widgets/ArtGen/ArtGenFileText.h>

namespace BECore {

    namespace {

        constexpr int kWriteIndent = 2;

    }  // namespace

    std::expected<String, String> CheckArtGenGpuAddress(StringView url) {
        auto address = CheckTodoAddress(url);
        if (!address) {
            return std::unexpected(
                String("the server's address must be https://host[:port] with no path; http:// only to localhost or 127.0.0.1, since a token must not cross a network in clear text"));
        }
        // The HTTP client takes a name or an IPv4 address; refused here, a sign-in does not fail at its first request
        if (address->find('[') != String::npos) {
            return std::unexpected(String("an IPv6 address is not supported: give the server's name or its IPv4 address"));
        }
        return std::move(*address);
    }

    std::expected<Optional<ArtGenGpuLogin>, String> ReadArtGenGpuLogin(const Path& userDirectory) {
        if (userDirectory.Empty()) {
            return Optional<ArtGenGpuLogin>();
        }
        const Path file = userDirectory / kArtGenGpuLoginFile;
        if (!GetFileInfo(file.View())) {
            return Optional<ArtGenGpuLogin>();
        }
        if (!IsPrivateFile(file.View())) {
            return std::unexpected(Format("{} can be read by other users: make it readable by you alone (chmod 600), or sign in again", kArtGenGpuLoginFile));
        }
        const auto text = ReadTextFile(file.View(), kMaxArtGenGpuLoginFileBytes);
        if (!text) {
            return std::unexpected(Format("{} cannot be read", kArtGenGpuLoginFile));
        }
        JsonTape tape;
        if (const auto parsed = tape.Parse(WithoutUtf8Bom(*text)); !parsed) {
            return std::unexpected(Format("{} is no JSON: {} at offset {}", kArtGenGpuLoginFile, parsed.error().message, parsed.error().offset));
        }
        const JsonView root(tape, 0);
        const Optional<String> url = GetParamString(root, "url");
        Optional<String> token = GetParamString(root, "token");
        if (!url || !token) {
            return std::unexpected(Format("{} holds no `url` and `token`", kArtGenGpuLoginFile));
        }
        auto address = CheckArtGenGpuAddress(*url);
        if (!address) {
            return std::unexpected(Format("{}: {}", kArtGenGpuLoginFile, address.error()));
        }
        if (!IsTodoHeaderToken(*token)) {
            return std::unexpected(Format("{}: the token is empty, too long or has a character a request cannot carry", kArtGenGpuLoginFile));
        }
        ArtGenGpuLogin login;
        login.url = std::move(*address);
        login.token = TodoSecret(std::move(*token));
        login.extra.Assign(root, {"url", "token"});
        return Optional<ArtGenGpuLogin>(std::move(login));
    }

    std::expected<void, String> WriteArtGenGpuLogin(const Path& userDirectory, const ArtGenGpuLogin& login) {
        if (userDirectory.Empty()) {
            return std::unexpected(String("there is no folder to keep the sign-in in"));
        }
        const auto address = CheckArtGenGpuAddress(login.url);
        if (!address) {
            return std::unexpected(address.error());
        }
        if (!IsTodoHeaderToken(login.token.Reveal())) {
            return std::unexpected(String("the token is empty, too long or has a character a request cannot carry"));
        }
        JsonMemberMap members = login.extra;
        members.SetWith("url", [&](JsonWriter& writer) { writer.Value(StringView(*address)); });
        members.SetWith("token", [&](JsonWriter& writer) { writer.Value(StringView(login.token.Reveal())); });
        String text;
        JsonWriter writer(text, kWriteIndent);
        members.Write(writer);
        text += '\n';
        const Path file = userDirectory / kArtGenGpuLoginFile;
        return WritePrivateFile(file.View(), text);
    }

    std::expected<void, String> DeleteArtGenGpuLogin(const Path& userDirectory) {
        if (userDirectory.Empty()) {
            return {};
        }
        const Path file = userDirectory / kArtGenGpuLoginFile;
        if (!GetFileInfo(file.View())) {
            return {};
        }
        return RemoveFile(file.View());
    }

}  // namespace BECore
