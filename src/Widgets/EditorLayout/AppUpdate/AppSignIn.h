#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/AppUpdate/CurlRequest.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <expected>

#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/Socket.h>
#endif

namespace BECore {

    /// The site a build is updated from
    struct AppUpdateSite {
        String origin;  ///< `https://host[:port]`
        String page;    ///< the page of the builds
    };

    /**
     * The site of a release that can be downloaded: @p releaseAddress is `https://<host>/api/v1/apps/<page>/latest` and @p offerUrl is
     * `https://<host>/<page>/` of the same host and page. None for anything else, such as a hand-hosted file, which offers no update.
     */
    [[nodiscard]] Optional<AppUpdateSite> ParseUpdateSite(StringView releaseAddress, StringView offerUrl);

    /// A new PKCE verifier (RFC 7636) of random bytes
    [[nodiscard]] String MakeSignInVerifier();

    /// The S256 challenge of @p verifier
    [[nodiscard]] String MakeSignInChallenge(StringView verifier);

    /// What the browser opens; the site sends it back to the loopback at @p port
    [[nodiscard]] String MakeSignInStartAddress(const AppUpdateSite& site, StringView challenge, uint16_t port);

    /// What the program asks for the session. It holds both secrets of the sign-in
    [[nodiscard]] String MakeSignInClaimAddress(const AppUpdateSite& site, StringView code, StringView verifier);

    /**
     * The code of a request line `GET /signed-in?...code=...`, of characters that stay themselves in an address; none for any other line.
     * The `host` the site adds is not read: the verifier goes only to the site this program opened.
     */
    [[nodiscard]] Optional<String> ParseSignInReturn(StringView requestLine);

    /// The cookies the response sets, `name=value; name=value`, names as sent; a cookie that is being cleared is left out
    [[nodiscard]] String ParseSignInCookies(StringView headers);

    /// A code that came back and where its session goes
    struct SignInClaim {
        AppUpdateSite site;
        String code;
        String verifier;
        Path sessionFile;
        StringView program = kCurlProgram;
    };

    /// Asks the site for the session of the code and keeps it for that origin. It blocks: not for the main thread
    [[nodiscard]] std::expected<void, String> ClaimAppSession(const SignInClaim& claim, const std::atomic<bool>& cancel);

#if BE_WITH_REMOTE_CONTROL

    /// How long a person has to sign in: a refusal at the provider never reaches the program
    inline constexpr std::chrono::milliseconds kSignInWaitLimit = std::chrono::minutes(5);

    /// The loopback port the browser brings the code to. Any process of the machine can reach it, so it gives a code and nothing else
    class SignInListener {
    public:
        [[nodiscard]] static std::expected<SignInListener, String> Open();

        [[nodiscard]] uint16_t GetPort() const {
            return _listener.GetLocalPort();
        }

        /// The code of the first request that is the return of the sign-in; other requests get 404 and the wait goes on. Ends with an error
        /// after @p limit, or soon after @p cancel became true. It blocks: not for the main thread
        [[nodiscard]] std::expected<String, String> WaitForCode(const std::atomic<bool>& cancel, std::chrono::milliseconds limit = kSignInWaitLimit);

    private:
        explicit SignInListener(Socket listener) : _listener(std::move(listener)) {}

        Socket _listener;
    };

#endif  // BE_WITH_REMOTE_CONTROL

}  // namespace BECore
