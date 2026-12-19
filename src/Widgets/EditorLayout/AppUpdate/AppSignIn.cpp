#include "AppSignIn.h"

#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/Base64.h>
#include <BECore/Utils/Sha256.h>
#include <Widgets/EditorLayout/AppUpdate/AppSession.h>
#include <random>

#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/HttpResponse.h>
#endif

namespace BECore {

    namespace {

        constexpr StringView kSecureScheme = "https://";
        constexpr StringView kLatestPrefix = "/api/v1/apps/";
        constexpr StringView kLatestSuffix = "/latest";
        constexpr StringView kReturnPath = "/signed-in";
        constexpr StringView kCodeKey = "code=";
        constexpr StringView kGet = "GET ";
        constexpr StringView kHttpVersion = " HTTP/1.";
        constexpr StringView kSetCookie = "set-cookie";
        constexpr StringView kClearingAttribute = "max-age=0";
        constexpr size_t kVerifierBytes = 32;
        constexpr size_t kMaxCodeBytes = 4096;
        constexpr uint32_t kClaimSeconds = 30;
        constexpr int kFirstSuccessStatus = 200;
        constexpr int kFirstRefusalStatus = 400;
        constexpr StringView kClaimConfigName = "signin.curl";
#if defined(SDL_PLATFORM_WINDOWS)
        constexpr StringView kNullDevice = "NUL";
#else
        constexpr StringView kNullDevice = "/dev/null";
#endif

        bool IsHost(StringView authority) {
            const size_t colon = authority.find(':');
            const StringView name = authority.substr(0, colon);
            return !name.empty() && std::all_of(name.begin(), name.end(), AsciiText::IsHostCharacter) && (colon == StringView::npos || AsciiText::IsPort(authority.substr(colon + 1)));
        }

        bool IsPageName(StringView name) {
            return !name.empty() && std::all_of(name.begin(), name.end(), [](char symbol) { return AsciiText::IsAlpha(symbol) || AsciiText::IsDigit(symbol) || symbol == '-' || symbol == '_'; });
        }

        /// The unreserved characters of a URI (RFC 3986), which a code of the site is made of
        bool IsCodeCharacter(char symbol) {
            return AsciiText::IsAlpha(symbol) || AsciiText::IsDigit(symbol) || symbol == '-' || symbol == '.' || symbol == '_' || symbol == '~';
        }

#if BE_WITH_REMOTE_CONTROL

        constexpr std::chrono::milliseconds kListenSlice{50};
        /// A connection that says nothing holds the others up no longer than this
        constexpr std::chrono::milliseconds kRequestLimit{3000};
        constexpr std::chrono::milliseconds kAnswerLimit{1000};
        constexpr size_t kMaxRequestLineBytes = 8 * 1024;
        constexpr size_t kReceiveBytes = 1024;
        constexpr StringView kDonePage = "<!doctype html><meta charset=\"utf-8\"><title>Signed in</title><p>You can close this tab and go back to the editor.</p>";

        /// The first line of what @p connection sends; none when it sends no whole one in time
        Optional<String> ReadRequestLine(Socket& connection, const std::atomic<bool>& cancel, std::chrono::steady_clock::time_point deadline) {
            if (!connection.SetReceiveTimeout(kListenSlice)) {
                return std::nullopt;
            }
            String text;
            Array<uint8_t, kReceiveBytes> buffer;
            while (!cancel.load() && std::chrono::steady_clock::now() < deadline && text.size() < kMaxRequestLineBytes) {
                const auto received = connection.Receive(Span<uint8_t>(buffer.data(), buffer.size()));
                if (!received) {
                    if (received.error() == SocketError::TimedOut) {
                        continue;
                    }
                    break;
                }
                text.append(reinterpret_cast<const char*>(buffer.data()), *received);
                if (const size_t end = text.find('\n'); end != String::npos) {
                    text.resize(end > 0 && text[end - 1] == '\r' ? end - 1 : end);
                    return text;
                }
            }
            return std::nullopt;
        }

        void Answer(Socket& connection, const HttpResponse& response) {
            const String bytes = BuildHttpResponse(response);
            if (connection.SendAll(AsBytes(bytes))) {
                // The rest of the request is unread, and closing over it would reset the connection before the browser has the page
                connection.FinishSending(kAnswerLimit);
            }
        }

#endif  // BE_WITH_REMOTE_CONTROL

    }  // namespace

    Optional<AppUpdateSite> ParseUpdateSite(StringView releaseAddress, StringView offerUrl) {
        if (!releaseAddress.starts_with(kSecureScheme)) {
            return std::nullopt;
        }
        const size_t slash = releaseAddress.find('/', kSecureScheme.size());
        if (slash == StringView::npos || !IsHost(releaseAddress.substr(kSecureScheme.size(), slash - kSecureScheme.size()))) {
            return std::nullopt;
        }
        const StringView origin = releaseAddress.substr(0, slash);
        StringView page = releaseAddress.substr(slash);
        if (!page.starts_with(kLatestPrefix) || !page.ends_with(kLatestSuffix) || page.size() < kLatestPrefix.size() + kLatestSuffix.size()) {
            return std::nullopt;
        }
        page = page.substr(kLatestPrefix.size(), page.size() - kLatestPrefix.size() - kLatestSuffix.size());
        if (!IsPageName(page) || offerUrl != StringView(Format("{}/{}/", origin, page))) {
            return std::nullopt;
        }
        return AppUpdateSite{.origin = String(origin.data(), origin.size()), .page = String(page.data(), page.size())};
    }

    String MakeSignInVerifier() {
        Array<uint8_t, kVerifierBytes> bytes;
        std::random_device random;
        for (uint8_t& byte : bytes) {
            byte = static_cast<uint8_t>(random());
        }
        return Base64UrlEncode(Span<const uint8_t>(bytes.data(), bytes.size()));
    }

    String MakeSignInChallenge(StringView verifier) {
        const Sha256Digest digest = Sha256(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(verifier.data()), verifier.size()));
        return Base64UrlEncode(Span<const uint8_t>(digest.data(), digest.size()));
    }

    String MakeSignInStartAddress(const AppUpdateSite& site, StringView challenge, uint16_t port) {
        return Format("{}/auth/app/start?challenge={}&return=http://127.0.0.1:{}{}", site.origin, challenge, port, kReturnPath);
    }

    String MakeSignInClaimAddress(const AppUpdateSite& site, StringView code, StringView verifier) {
        return Format("{}/auth/app/claim?code={}&verifier={}", site.origin, code, verifier);
    }

    Optional<String> ParseSignInReturn(StringView requestLine) {
        if (!requestLine.starts_with(kGet)) {
            return std::nullopt;
        }
        StringView target = requestLine.substr(kGet.size());
        const size_t space = target.find(' ');
        if (space == StringView::npos || !target.substr(space).starts_with(kHttpVersion)) {
            return std::nullopt;
        }
        target = target.substr(0, space);
        if (!target.starts_with(kReturnPath) || target.substr(kReturnPath.size()).substr(0, 1) != "?") {
            return std::nullopt;
        }

        StringView query = target.substr(kReturnPath.size() + 1);
        Optional<StringView> code;
        while (!query.empty()) {
            const size_t next = query.find('&');
            const StringView pair = query.substr(0, next);
            if (pair.starts_with(kCodeKey)) {
                if (code) {
                    return std::nullopt;
                }
                code = pair.substr(kCodeKey.size());
            }
            query = next == StringView::npos ? StringView() : query.substr(next + 1);
        }
        if (!code || code->empty() || code->size() > kMaxCodeBytes || !std::all_of(code->begin(), code->end(), IsCodeCharacter)) {
            return std::nullopt;
        }
        return String(code->data(), code->size());
    }

    String ParseSignInCookies(StringView headers) {
        String cookies;
        for (const String& value : FindResponseHeaders(headers, kSetCookie)) {
            const StringView text = value;
            const StringView pair = AsciiText::TrimWhitespace(text.substr(0, text.find(';')));
            const size_t equals = pair.find('=');
            const bool cleared = AsciiText::ToLowerString(text).find(kClearingAttribute.data()) != String::npos;
            if (equals == StringView::npos || equals == 0 || equals + 1 == pair.size() || cleared) {
                continue;
            }
            if (!cookies.empty()) {
                cookies.append("; ");
            }
            cookies.append(pair.data(), pair.size());
        }
        return cookies;
    }

    std::expected<void, String> ClaimAppSession(const SignInClaim& claim, const std::atomic<bool>& cancel) {
        if (claim.sessionFile.Empty()) {
            return std::unexpected(String("there is no folder to keep the session in"));
        }
        const CurlRequest request{.program = claim.program,
                                  .options = {"--max-time", Format("{}", kClaimSeconds), "--output", String(kNullDevice)},
                                  .url = MakeSignInClaimAddress(claim.site, claim.code, claim.verifier),
                                  .configFile = claim.sessionFile.Parent() / kClaimConfigName};
        const auto answer = RunCurlRequest(request, cancel);
        if (!answer) {
            return std::unexpected(answer.error());
        }
        if (answer->exitCode != 0) {
            return std::unexpected(Format("curl ended with {}: {}", answer->exitCode, answer->error));
        }
        // The site answers with a redirect, which is not followed: the cookie is all that is wanted
        if (answer->httpStatus < kFirstSuccessStatus || answer->httpStatus >= kFirstRefusalStatus) {
            return std::unexpected(Format("the site refused the sign-in with status {}", answer->httpStatus));
        }
        const String cookies = ParseSignInCookies(answer->headers);
        if (cookies.empty()) {
            return std::unexpected(String("the site sent no session"));
        }
        return SaveAppSession(claim.sessionFile, claim.site.origin, cookies);
    }

#if BE_WITH_REMOTE_CONTROL

    std::expected<SignInListener, String> SignInListener::Open() {
        auto listener = Socket::Listen(0);
        if (!listener) {
            return std::unexpected(std::move(listener.error()));
        }
        return SignInListener(std::move(*listener));
    }

    std::expected<String, String> SignInListener::WaitForCode(const std::atomic<bool>& cancel, std::chrono::milliseconds limit) {
        const auto deadline = std::chrono::steady_clock::now() + limit;
        while (!cancel.load()) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                return std::unexpected(String("the sign-in did not come back in time"));
            }
            auto connection = _listener.Accept(kListenSlice);
            if (!connection) {
                if (connection.error() == SocketError::TimedOut) {
                    continue;
                }
                return std::unexpected(String("cannot listen for the sign-in"));
            }
            const Optional<String> line = ReadRequestLine(*connection, cancel, std::min(deadline, std::chrono::steady_clock::now() + kRequestLimit));
            if (!line) {
                continue;
            }
            Optional<String> code = ParseSignInReturn(*line);
            if (!code) {
                Answer(*connection, MakeErrorResponse(HttpError{.status = HttpStatus::kNotFound, .message = "not found"}));
                continue;
            }
            Answer(*connection, HttpResponse{.headers = {{"Content-Type", "text/html; charset=utf-8"}, {"Cache-Control", "no-store"}}, .body = String(kDonePage)});
            return std::move(*code);
        }
        return std::unexpected(String("cancelled"));
    }

#endif  // BE_WITH_REMOTE_CONTROL

}  // namespace BECore
