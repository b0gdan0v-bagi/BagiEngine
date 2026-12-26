#pragma once

#include <BECore/Control/ControlService.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <RemoteControl/HttpResponse.h>
#include <RemoteControl/WebSocketHandshake.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/// One HTTP/1.1 request of the local server, read without a socket. The input is a stranger's (any process of the machine, and
/// any web page a browser shows), so what is not plainly right is refused, and who asks is judged before the body is taken.
namespace BECore {

    /// The longest head, its blank line included
    inline constexpr size_t kMaxHttpHeadBytes = kMaxHandshakeBytes;

    /// The longest body: a body is a request of the control API
    inline constexpr size_t kMaxHttpBodyBytes = ControlService::kMaxRequestBytes;

    struct HttpRequest {
        String method;
        String target;
        /// In the order they came, the names in lower case, the values without the blanks around them
        Vector<HttpHeader> headers;
        /// Nullopt without a `Content-Length`; a number too large to hold is the largest there is
        Optional<size_t> contentLength;
        String body;

        /// The first header named @p lowerName, nullptr when there is none
        [[nodiscard]] const String* FindHeader(StringView lowerName) const;
    };

    /**
     * @brief Parses the head of a request: the request line and the headers, up to and with the empty line. The body is not read.
     *
     * Strict, because a head that two readers understand differently is how one request hides another: every line ends in CR LF,
     * the request line is `METHOD target HTTP/1.1` with single spaces, a name is a token with nothing before the colon, no header
     * is folded or has a control character, and a header the server acts on comes once. A `Transfer-Encoding` is refused (501),
     * so the length of the body is `Content-Length` alone.
     */
    [[nodiscard]] std::expected<HttpRequest, HttpError> ParseHttpRequestHead(StringView head);

    /// The token of `Authorization: Bearer <token>`; empty without one
    [[nodiscard]] StringView GetBearerToken(const HttpRequest& request);

    /// Whether @p given is @p secret, in a time that does not tell where they differ. False for an empty @p secret, so a token
    /// that was never made admits nobody
    [[nodiscard]] bool IsSameSecret(StringView given, StringView secret);

    /// Who the local server is for, so what a request has to show to be admitted
    CORE_ENUM(HttpPolicyKind, uint8_t,
              Tool,   ///< a program of this machine that posts, with a token
              Pages)  ///< a browser of this machine that reads files

    /// Who may ask the local server, and for what
    struct HttpLocalPolicy {
        HttpPolicyKind kind = HttpPolicyKind::Tool;

        /// The one target a Tool may post to. Pages admit every target: what it names is for the handler to judge
        String path = "/mcp";

        /// Whether a bearer token may post; asked only with a token that is not empty, on the thread that reads the request (so
        /// it has to be safe from any thread when several connections share the policy). Compare with IsSameSecret(). Empty
        /// admits nobody
        MoveOnlyFunction<bool(StringView token)> acceptsToken;
    };

    /**
     * @brief Judges a request by its head; nullopt when it may send its body.
     *
     * In this order, so that a stranger learns nothing about the protocol: `Host` names this machine (403; 400 without one),
     * which defeats DNS rebinding, and then by the kind of the policy. A Tool: there is no `Origin` at all (403: only a browser
     * sends it, and no page is a client of this server), the bearer token is accepted (401), the target is the path of the
     * policy (404), the method is `POST` (405), and the body has a length (411) of at most kMaxHttpBodyBytes (413). Pages: an
     * `Origin`, when there is one, is a page of this machine (403), the method is `GET` or `HEAD` (405), and there is no body (413).
     */
    [[nodiscard]] Optional<HttpError> CheckLocalRequest(const HttpRequest& request, const HttpLocalPolicy& policy);

    CORE_ENUM(HttpReadState, uint8_t, NeedMore, Complete, Refused)

    /**
     * @brief Takes the bytes of one connection as they arrive and makes a request of them under a policy.
     *
     * The head is judged (ParseHttpRequestHead(), CheckLocalRequest()) as soon as it is whole, so the body of a refused request
     * is never held. It buffers at most kMaxHttpHeadBytes of a head and the announced body. Complete and Refused are final:
     * what is fed afterwards is dropped, a second request of the connection included.
     */
    class HttpRequestReader {
    public:
        /// @p policy has to outlive the reader
        explicit HttpRequestReader(const HttpLocalPolicy& policy) : _policy(policy) {}

        HttpReadState Feed(Span<const uint8_t> bytes);

        [[nodiscard]] HttpReadState GetState() const {
            return _state;
        }

        /// The request, whole only in the state Complete
        [[nodiscard]] const HttpRequest& GetRequest() const {
            return _request;
        }

        /// Why the request is refused, in the state Refused
        [[nodiscard]] const HttpError& GetError() const {
            return _error;
        }

    private:
        /// Takes what belongs to the head from @p bytes and returns how much that was
        size_t FeedHead(Span<const uint8_t> bytes);
        void FeedBody(Span<const uint8_t> bytes);
        void Refuse(HttpError error);

        const HttpLocalPolicy& _policy;
        HttpReadState _state = HttpReadState::NeedMore;
        String _head;
        bool _headDone = false;
        HttpRequest _request;
        HttpError _error;
    };

}  // namespace BECore
