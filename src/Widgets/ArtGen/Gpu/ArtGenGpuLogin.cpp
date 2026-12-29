#include "ArtGenGpuLogin.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>
#include <Widgets/Todo/SignInFile.h>

namespace BECore {

    std::expected<String, String> CheckArtGenGpuAddress(StringView url) {
        auto address = CheckTodoAddress(url);
        if (!address) {
            if (address.error() == kTodoIpv6Refusal) {
                return address;
            }
            return std::unexpected(
                String("the server's address must be https://host[:port] with no path; http:// only to localhost or 127.0.0.1, since a token must not cross a network in clear text"));
        }
        return address;
    }

    std::expected<Optional<ArtGenGpuLogin>, String> ReadArtGenGpuLogin(const Path& userDirectory) {
        const auto text = ReadSignInFile(userDirectory, kArtGenGpuLoginFile, kMaxArtGenGpuLoginFileBytes);
        if (!text) {
            return std::unexpected(text.error());
        }
        if (!*text) {
            return Optional<ArtGenGpuLogin>();
        }
        JsonTape tape;
        if (const auto parsed = tape.Parse(**text); !parsed) {
            return std::unexpected(Format("{} is no JSON: {} at offset {}", kArtGenGpuLoginFile, parsed.error().message, parsed.error().offset));
        }
        const JsonView root(tape, 0);
        if (!GetParamString(root, "url") || !GetParamString(root, "token")) {
            return std::unexpected(Format("{} holds no `url` and `token`", kArtGenGpuLoginFile));
        }
        auto keys = ReadSignInKeys(root, kArtGenGpuLoginFile, &CheckArtGenGpuAddress);
        if (!keys) {
            return std::unexpected(std::move(keys.error()));
        }
        ArtGenGpuLogin login;
        login.url = std::move(keys->url);
        login.token = std::move(keys->token);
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
        return WriteSignInFile(userDirectory, kArtGenGpuLoginFile, login.extra, *address, login.token);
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
