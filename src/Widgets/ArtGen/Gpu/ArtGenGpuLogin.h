#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <Widgets/Todo/TodoLogin.h>
#include <expected>

namespace BECore {

    /// The sign-in to the server of "My GPU machine", in the editor's user folder
    inline constexpr StringView kArtGenGpuLoginFile = "artgen-gpu-login.json";

    /// A larger file is not read: it holds an address and a token
    inline constexpr size_t kMaxArtGenGpuLoginFileBytes = 16 * 1024;

    /// Where the server is and the token that may order and read art runs there
    struct ArtGenGpuLogin {
        String url;
        TodoSecret token;
        /// Keys of the file this build does not know, written back with the file
        JsonMemberMap extra;
    };

    template <>
    struct Formatter<ArtGenGpuLogin> : TextFormatter {
        FormatContext::iterator Format(const ArtGenGpuLogin& login, FormatContext& ctx) const {
            return FormatText(BECore::Format("ArtGenGpuLogin{{url={}, token={}}}", login.url, login.token), ctx);
        }
    };

    /// CheckTodoAddress() (https, or http to this machine, with no path) with a sentence that speaks of this server; the result is the form
    /// that is stored and requested
    [[nodiscard]] std::expected<String, String> CheckArtGenGpuAddress(StringView url);

    /**
     * @brief Reads the sign-in of @p userDirectory: none when there is no folder or no file, an error sentence for a file that is unusable
     *
     * Unusable: others can read it (`IsPrivateFile`), it does not parse, or its `url` or `token` is missing or not one a request can go to or
     * carry. A sentence names the file, never the token.
     */
    [[nodiscard]] std::expected<Optional<ArtGenGpuLogin>, String> ReadArtGenGpuLogin(const Path& userDirectory);

    /// Writes @p login, readable by the user alone, with the checks of the reader
    [[nodiscard]] std::expected<void, String> WriteArtGenGpuLogin(const Path& userDirectory, const ArtGenGpuLogin& login);

    /// Signs out: removes the file; success when there is none
    [[nodiscard]] std::expected<void, String> DeleteArtGenGpuLogin(const Path& userDirectory);

}  // namespace BECore
