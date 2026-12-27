#include "HttpClient.h"

#include <BECore/Utils/AsciiText.h>
#include <RemoteControl/Tls/ClientStream.h>
#include <RemoteControl/WebSocketHandshake.h>
#include <RemoteControl/WebSocketUrl.h>

namespace BECore {

    namespace {

        constexpr StringView kSchemeSeparator = "://";
        constexpr size_t kReadChunkBytes = 16 * 1024;
        constexpr size_t kWriteBlockBytes = 16 * 1024;

        std::unexpected<HttpClientError> Fail(HttpClientErrorKind kind, String text) {
            return std::unexpected(HttpClientError{kind, std::move(text)});
        }

        WebSocketUrl ToWebSocketUrl(const HttpUrl& url) {
            return WebSocketUrl{url.secure, url.host, url.port, url.pathAndQuery};
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        /// What a failed connect was: the cancel and the deadline are the caller's and the clock's, then the text of the stream tells the TLS step
        /// from the lookup and the TCP connect (the texts of Socket never start with `TLS`)
        HttpClientError ClassifyConnectFailure(const HttpUrl& url, String text, const std::atomic<bool>* cancel, std::chrono::steady_clock::time_point deadline) {
            if (cancel != nullptr && cancel->load()) {
                return {HttpClientErrorKind::Cancelled, std::move(text)};
            }
            if (Contains(text, "timed out") || Contains(text, "in time") || std::chrono::steady_clock::now() >= deadline) {
                return {HttpClientErrorKind::Timeout, std::move(text)};
            }
            const StringView view = text;
            if (url.secure && (view.starts_with("TLS") || view.starts_with(kTlsUnsupported))) {
                return {HttpClientErrorKind::Tls, std::move(text)};
            }
            return {HttpClientErrorKind::Connect, std::move(text)};
        }

        /// What a failed send or receive was: a stream also fails because the cancel or the deadline cut what it did, and then
        /// that is what the caller is told, not the stream's text
        std::unexpected<HttpClientError> FailStream(const ClientStream& stream, bool secure, String fallback, const String& target, const std::atomic<bool>* cancel,
                                                    std::chrono::steady_clock::time_point deadline) {
            if (cancel != nullptr && cancel->load()) {
                return Fail(HttpClientErrorKind::Cancelled, Format("the request to {} was cancelled", target));
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                return Fail(HttpClientErrorKind::Timeout, Format("no complete answer from {} in time", target));
            }
            String why = stream.GetLastError();
            return Fail(secure ? HttpClientErrorKind::Tls : HttpClientErrorKind::Connect, why.empty() ? std::move(fallback) : std::move(why));
        }

        std::expected<HttpClientResponse, HttpClientError> Exchange(ClientStream& stream, const HttpUrl& url, const String& requestBytes, size_t maxBodyBytes, const std::atomic<bool>* cancel,
                                                                    std::chrono::steady_clock::time_point deadline) {
            const String target = Format("{}:{}", url.host, url.port);
            // In blocks, so that cancel and the deadline act between them while a slow peer takes a large body
            const Span<const uint8_t> request = AsBytes(requestBytes);
            for (size_t sent = 0; sent < request.size(); sent += kWriteBlockBytes) {
                if (cancel != nullptr && cancel->load()) {
                    return Fail(HttpClientErrorKind::Cancelled, Format("the request to {} was cancelled", target));
                }
                if (std::chrono::steady_clock::now() >= deadline) {
                    return Fail(HttpClientErrorKind::Timeout, Format("the request to {} was not taken in time", target));
                }
                if (!stream.SendAll(request.subspan(sent, std::min(kWriteBlockBytes, request.size() - sent)))) {
                    return FailStream(stream, url.secure, Format("sending the request to {} failed", target), target, cancel, deadline);
                }
            }

            HttpResponseReader reader(maxBodyBytes);
            Array<uint8_t, kReadChunkBytes> chunk;
            HttpResponseState state = HttpResponseState::NeedMore;
            while (state == HttpResponseState::NeedMore) {
                if (cancel != nullptr && cancel->load()) {
                    return Fail(HttpClientErrorKind::Cancelled, Format("the request to {} was cancelled", target));
                }
                // Zero would mean "wait for ever" to the stream, so a deadline that is (nearly) reached ends the read
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
                if (left <= std::chrono::milliseconds::zero()) {
                    return Fail(HttpClientErrorKind::Timeout, Format("no complete answer from {} in time", target));
                }
                stream.SetReceiveTimeout(std::min(left, Socket::kWakeInterval));
                const auto received = stream.Receive(Span<uint8_t>(chunk.data(), chunk.size()));
                if (received) {
                    state = reader.Feed(Span<const uint8_t>(chunk.data(), *received));
                } else if (received.error() == SocketError::Closed) {
                    state = reader.Finish();
                    break;
                } else if (received.error() == SocketError::Failed) {
                    return FailStream(stream, url.secure, Format("the connection to {} broke", target), target, cancel, deadline);
                }
            }

            if (state == HttpResponseState::Done) {
                return reader.TakeResponse();
            }
            const HttpClientErrorKind kind = reader.GetFault() == HttpResponseFault::TooLarge ? HttpClientErrorKind::TooLarge : HttpClientErrorKind::Protocol;
            return Fail(kind, Format("the answer from {} is not usable: {}", target, reader.GetError()));
        }

    }  // namespace

    std::expected<HttpUrl, String> ParseHttpUrl(StringView text) {
        if (text.size() > kMaxWebSocketUrlBytes) {  // the swapped text is shorter, so its own check would let two bytes more pass
            return std::unexpected(Format("the URL is longer than {} bytes", kMaxWebSocketUrlBytes));
        }
        const size_t separator = text.find(kSchemeSeparator);
        if (separator == StringView::npos) {
            return std::unexpected(String("the URL has no scheme (expected http:// or https://)"));
        }
        const String scheme = AsciiText::ToLowerString(text.substr(0, separator));
        if (scheme != "http" && scheme != "https") {
            return std::unexpected(Format("the scheme '{}' is not http or https", QuoteForMessage(scheme)));
        }
        // The same grammar and limits: only the scheme's name differs, so the other parser does the work
        const String swapped = Format("{}{}", scheme == "https" ? "wss" : "ws", text.substr(separator));
        const auto parsed = ParseWebSocketUrl(swapped);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        return HttpUrl{parsed->secure, parsed->host, parsed->port, parsed->pathAndQuery};
    }

    String GetHostHeader(const HttpUrl& url) {
        return GetHostHeader(ToWebSocketUrl(url));
    }

    bool IsLoopbackHost(StringView host) {
        return host == "localhost" || host == "127.0.0.1";
    }

    std::expected<HttpClientResponse, HttpClientError> HttpClient::Send(const HttpUrl& url, HttpClientRequest request, const HttpClientSettings& settings, const std::atomic<bool>* cancel) {
        if (!request.bearerToken.empty() && !url.secure && !IsLoopbackHost(url.host)) {
            return Fail(HttpClientErrorKind::Url, Format("insecure_token: not sending a token to http://{} in clear text; use https", QuoteForMessage(url.host)));
        }
        request.host = GetHostHeader(url);
        request.path = url.pathAndQuery;
        const auto bytes = BuildHttpRequest(request);
        if (!bytes) {
            return Fail(HttpClientErrorKind::Url, Format("the request is not valid: {}", bytes.error()));
        }

        const auto deadline = std::chrono::steady_clock::now() + settings.totalTimeout;
        const std::chrono::milliseconds connectTimeout = std::min(settings.connectTimeout, settings.totalTimeout);
        auto connected = ClientStream::Connect(ToWebSocketUrl(url), settings.tls, connectTimeout, deadline, cancel);
        if (!connected) {
            return std::unexpected(ClassifyConnectFailure(url, std::move(connected.error()), cancel, deadline));
        }
        ClientStream stream = std::move(*connected);
        auto result = Exchange(stream, url, *bytes, settings.maxBodyBytes, cancel, deadline);
        stream.Close();
        return result;
    }

}  // namespace BECore
