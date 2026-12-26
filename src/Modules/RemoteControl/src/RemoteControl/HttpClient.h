#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <RemoteControl/HttpClientMessage.h>
#include <RemoteControl/Tls/TlsStream.h>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// An `http://` or `https://` address split into what a client needs to connect
    struct HttpUrl {
        bool secure = false;        // https
        String host;                // lower case, a name or an IPv4 literal
        uint16_t port = 0;          // written, or the default of the scheme
        String pathAndQuery = "/";  // starts with '/', the query is kept
    };

    /**
     * @brief Parses `http://host[:port][/path][?query]` (the scheme `https` too; any case).
     *
     * The rules and the limits are ParseWebSocketUrl()'s (the scheme is the one difference): IPv4 or a name, no IPv6, no userinfo, no
     * fragment, no blank or non-ASCII byte. The port defaults to 80 (443 for https). The error is a message for the log.
     */
    [[nodiscard]] std::expected<HttpUrl, String> ParseHttpUrl(StringView text);

    /// The `Host` header value for a request to @p url: the port is left out when it is the default of the scheme
    [[nodiscard]] String GetHostHeader(const HttpUrl& url);

    /// True for the addresses of this machine that a bearer token may cross in clear text: `localhost` and `127.0.0.1`
    [[nodiscard]] bool IsLoopbackHost(StringView host);

    struct HttpClientSettings {
        /// The one deadline of a Send(): the name lookup, the TCP connect, the TLS handshake, the request and the answer. The lookup and the
        /// write of the request are the waits it cannot cut (Socket::Connect(), Socket::SendAll())
        std::chrono::milliseconds totalTimeout{30000};
        /// The TCP connect's own limit, cut to what is left of totalTimeout
        std::chrono::milliseconds connectTimeout{10000};
        /// A body over this is TooLarge, as soon as the answer announces or shows it
        size_t maxBodyBytes = kDefaultMaxHttpBodyBytes;
        /// For `https://`; a test puts a fake backend in `factory`
        TlsClientOptions tls;
    };

    /// What a failed Send() is about, so a caller tells "offline" (Connect, Tls, Timeout) from "not understood" (Protocol, TooLarge) and from its own doing
    CORE_ENUM(HttpClientErrorKind, uint8_t, Url, Connect, Tls, Timeout, Cancelled, Protocol, TooLarge)

    struct HttpClientError {
        HttpClientErrorKind kind = HttpClientErrorKind::Url;
        /// A sentence for a log: it names the host and port, never the token and never a text of the server
        String text;
    };

    /**
     * @brief An HTTP/1.1 client over ClientStream: one request, one connection, one answer.
     *
     * **Blocking:** Send() runs on the caller's thread for up to totalTimeout, so it belongs on a thread of its own, never the main one.
     * One call may run per thread at a time; the calls share nothing.
     */
    class HttpClient {
    public:
        /**
         * @brief Sends @p request to @p url and reads the answer under settings.totalTimeout.
         *
         * `host` and `path` of @p request are taken from @p url. @p cancel is read from this thread and set from another: Send() then
         * ends with Cancelled within Socket::kWakeInterval (the name lookup and the write of the request excepted). The stream is closed on every path.
         *
         * **A bearer token is never sent in clear text across a network:** a request that carries one to an `http://` host that is not
         * the loopback is refused (Url, "insecure_token") before anything connects. The token is only written as the `Authorization` header and
         * is in no error text. A redirect is an error, not followed (Protocol). Neither the deadline nor `cancel` cuts the write of the
         * request: a peer that stops reading a large body holds the call as long as the connection lives.
         */
        [[nodiscard]] static std::expected<HttpClientResponse, HttpClientError> Send(const HttpUrl& url, HttpClientRequest request, const HttpClientSettings& settings,
                                                                                     const std::atomic<bool>* cancel = nullptr);
    };

}  // namespace BECore
