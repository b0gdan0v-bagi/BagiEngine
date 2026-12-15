#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <RemoteControl/HttpResponse.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/// The messages of an HTTP/1.1 client without a socket: the request it writes and the answer it reads. The answer is a stranger's
/// bytes (a service, a proxy, whatever answers on the address), so what is not plainly right is an error, and nothing is held
/// beyond a limit. Whoever sends it (HttpClient) only moves the bytes.
namespace BECore {

    /// The longest head of an answer, its blank line included
    inline constexpr size_t kMaxHttpResponseHeadBytes = 16 * 1024;

    /// The most header lines in the head of an answer
    inline constexpr size_t kMaxHttpResponseHeaders = 64;

    /// The most `1xx` heads that may come before the final one
    inline constexpr size_t kMaxInterimResponses = 8;

    /// The longest line of the chunked framing: a chunk size and its extension
    inline constexpr size_t kMaxHttpChunkLineBytes = 1024;

    /// The most lines, and bytes in all, of the trailers after the last chunk
    inline constexpr size_t kMaxHttpTrailerLines = 64;
    inline constexpr size_t kMaxHttpTrailerBytes = 8 * 1024;

    /// The longest body a reader takes unless its owner says otherwise
    inline constexpr size_t kDefaultMaxHttpBodyBytes = 8 * 1024 * 1024;

    /// One request to write. Only `GET` and `POST`
    struct HttpClientRequest {
        String method = "GET";
        /// The `Host` header's value: GetHostHeader() of the address (the port is left out when it is the scheme's own)
        String host;
        /// Starts with `/`, printable ASCII without a blank
        String path = "/";
        /// Written as `Authorization: Bearer <token>` and nowhere else; empty sends none. Printable ASCII without a blank
        String bearerToken;
        /// Besides what the writer adds itself: a name it writes (`Host`, `Authorization`, `Content-Length`, `Connection`, ...) is refused
        Vector<HttpHeader> headers;
        /// Only of a `POST`; its `Content-Length` is written, also for an empty body
        String body;
    };

    /**
     * @brief The bytes of @p request, or the sentence that says what is wrong with it.
     *
     * One request per connection (`Connection: close`), the body of the answer is not encoded (`Accept-Encoding: identity`). A CR, LF or
     * any other control character in a name or a value, a name that is no token, a method that is neither `GET` nor `POST` and a path
     * that does not start with `/` are errors: a text from a person or a file can reach any of them and must not start a header or a
     * request of its own. The token is only taken from `bearerToken`, so no sentence of an error or line of a log that quotes the
     * headers can hold it, and no error sentence holds it either.
     */
    [[nodiscard]] std::expected<String, String> BuildHttpRequest(const HttpClientRequest& request);

    /// What the reader makes of an answer
    struct HttpClientResponse {
        int status = 0;
        /// The `ETag` as the server wrote it (the quotes and a `W/` included); empty without one
        String etag;
        String contentType;
        String body;
    };

    CORE_ENUM(HttpResponseState, uint8_t, NeedMore, Done, Failed)

    /// What Failed is about: a caller tells a body that is too long from an answer that is not HTTP
    CORE_ENUM(HttpResponseFault, uint8_t, None, Protocol, TooLarge)

    /// Where HttpResponseReader is in the answer: the head, then one way of framing the body
    CORE_ENUM(HttpResponsePhase, uint8_t, Head, FixedBody, UntilClose, ChunkSize, ChunkData, ChunkDataEnd, Trailers)

    /**
     * @brief Takes the bytes of one answer as they arrive, until the stream ends, and makes a response of them.
     *
     * Strict, as ParseHttpRequestHead() is: CR LF only, no folded or control character in a header, a status of three digits. The
     * rules of the body:
     * - `204` and `304` have none, whatever their headers say; a `1xx` head is skipped (at most kMaxInterimResponses of them)
     * - every other `3xx` is an error: a redirect is never followed, and a proxy that answers one shows as a refusal
     * - a `Content-Encoding` other than `identity` is an error: nothing here decompresses
     * - `Content-Length` is digits and nothing else; two that differ are an error; one together with `Transfer-Encoding` is an error
     * - `Transfer-Encoding` is `chunked` or an error: the chunk size is hex, the extensions and the trailers are read and dropped (their
     *   lines and bytes are bounded), the sum of the chunks is under the limit
     * - with neither, the body ends with the stream: the answer is Done in Finish() only
     *
     * A body over the limit fails (TooLarge) when it is announced or seen, so a long one is never held. Done and Failed are final:
     * what is fed afterwards is dropped (the connection takes one request, so nothing may follow). The result of the same bytes does
     * not depend on how they are cut into Feed() calls.
     */
    class HttpResponseReader {
    public:
        explicit HttpResponseReader(size_t maxBodyBytes = kDefaultMaxHttpBodyBytes) : _maxBodyBytes(maxBodyBytes) {}

        HttpResponseState Feed(Span<const uint8_t> bytes);

        /// The stream ended: a body that has no length is complete now, anything else that is not is an error
        HttpResponseState Finish();

        [[nodiscard]] HttpResponseState GetState() const {
            return _state;
        }

        /// The response, whole only in the state Done
        [[nodiscard]] const HttpClientResponse& GetResponse() const {
            return _response;
        }

        /// Moves the response out; only in the state Done
        [[nodiscard]] HttpClientResponse TakeResponse() {
            return std::move(_response);
        }

        /// Why the answer failed, in the state Failed: a sentence for a log, printable and short
        [[nodiscard]] const String& GetError() const {
            return _error;
        }

        [[nodiscard]] HttpResponseFault GetFault() const {
            return _fault;
        }

    private:
        /// What the head of the final answer said
        struct HeadFacts {
            int status = 0;
            String etag;
            String contentType;
            Optional<size_t> contentLength;
            bool hasTransferEncoding = false;
            bool chunked = false;
        };

        size_t FeedHead(Span<const uint8_t> bytes);
        size_t FeedFixedBody(Span<const uint8_t> bytes);
        size_t FeedUntilClose(Span<const uint8_t> bytes);
        size_t FeedChunkSize(Span<const uint8_t> bytes);
        size_t FeedChunkData(Span<const uint8_t> bytes);
        size_t FeedChunkDataEnd(Span<const uint8_t> bytes);
        size_t FeedTrailers(Span<const uint8_t> bytes);
        /// Takes bytes up to the end of a line of the chunked framing; in @p complete the line, its CR LF dropped, is whole in `_line`
        size_t TakeLine(Span<const uint8_t> bytes, bool& complete);
        void OnChunkSizeLine();
        void OnTrailerLine();
        /// Reads a head into @p facts; false after Fail()
        bool ParseHead(StringView head, HeadFacts& facts);
        void BeginBody(HeadFacts& facts);
        void Fail(HttpResponseFault fault, String text);
        void Complete();

        size_t _maxBodyBytes;
        HttpResponseState _state = HttpResponseState::NeedMore;
        HttpResponseFault _fault = HttpResponseFault::None;
        HttpResponsePhase _phase = HttpResponsePhase::Head;
        String _head;
        size_t _interimResponses = 0;
        HttpClientResponse _response;
        String _error;
        /// FixedBody: what is left of the announced length; ChunkData: what is left of the chunk
        size_t _remaining = 0;
        String _line;
        size_t _trailerLines = 0;
        size_t _trailerBytes = 0;
        /// ChunkDataEnd: how many of the CR LF after a chunk are read
        uint8_t _crlfRead = 0;
    };

}  // namespace BECore
