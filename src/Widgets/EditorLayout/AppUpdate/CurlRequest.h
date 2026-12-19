#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <SDL3/SDL_platform_defines.h>
#include <atomic>
#include <expected>

namespace BECore {

#if defined(SDL_PLATFORM_MACOS)
    /// The system's own: what `PATH` names first may be anything
    inline constexpr StringView kCurlProgram = "/usr/bin/curl";
#else
    inline constexpr StringView kCurlProgram = "curl";
#endif

    /**
     * An `https://` request of `curl` whose address or cookie is a secret. Both go into a `--config` file only the person can read, never
     * on the command line, which every process of the machine sees. No redirect is followed, so nothing is sent to a second address.
     */
    struct CurlRequest {
        StringView program = kCurlProgram;
        /// What the request adds to the arguments; nothing secret
        Vector<String> options;
        String url;
        /// `name=value; name=value`; empty: none
        String cookie;
        /// Where the private config lies while the request runs; removed afterwards
        Path configFile;
    };

    struct CurlAnswer {
        int exitCode = 0;
        /// 0 when no answer came
        int httpStatus = 0;
        /// The head of every response, as the server sent them
        String headers;
        /// What curl said of its failure, on one line
        String error;
    };

    /// The command line of @p request: the program first, neither the address nor the cookie in it
    [[nodiscard]] Vector<String> MakeCurlArguments(const CurlRequest& request);

    /// The text of the `--config` file; an error for an address or a cookie with a control character, which would start a line of its own
    [[nodiscard]] std::expected<String, String> MakeCurlConfig(StringView url, StringView cookie);

    /// The values of the header @p name, in any case, of the last response in @p headers
    [[nodiscard]] Vector<String> FindResponseHeaders(StringView headers, StringView name);

    /// Runs the request to its end, or until @p cancel is true. It blocks for as long as the transfer takes: not for the main thread
    [[nodiscard]] std::expected<CurlAnswer, String> RunCurlRequest(const CurlRequest& request, const std::atomic<bool>& cancel);

}  // namespace BECore
