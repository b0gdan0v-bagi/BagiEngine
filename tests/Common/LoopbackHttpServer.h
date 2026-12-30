#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/StringUtils.h>
#include <Common/Wait.h>
#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/Socket.h>
#include <atomic>
#include <gtest/gtest.h>
#include <thread>
#endif

namespace BECore::Tests {

    /// One HTTP request as a test server reads it
    struct HttpRequestText {
        /// The request line and the headers, through the blank line
        String head;
        /// As many bytes as `Content-Length` announces
        String body;
    };

    /// The value of the header @p name of @p head; empty when the head has none
    inline String HttpHeaderOf(const String& head, StringView name) {
        const String needle = Format("\r\n{}: ", name);
        const size_t at = head.find(needle);
        if (at == String::npos) {
            return {};
        }
        const size_t start = at + needle.size();
        return head.substr(start, head.find("\r\n", start) - start);
    }

    /// Reads one request into @p received: @p fill appends to it what has arrived, waiting a moment for it at most, and answers false when no more
    /// is to be read. Empty when the request did not come whole by then or within kWaitLimit
    template <typename TFill>
    [[nodiscard]] Optional<HttpRequestText> ReadHttpRequest(String& received, TFill&& fill) {
        Optional<HttpRequestText> request;
        WaitUntil([&] {
            const bool more = fill(received);
            const size_t headEnd = received.find("\r\n\r\n");
            if (headEnd != String::npos) {
                const size_t bodyAt = headEnd + 4;
                String head = received.substr(0, bodyAt);
                const size_t bodyBytes = StringUtils::ParseNumber<size_t>(HttpHeaderOf(head, "Content-Length")).value_or(0);
                if (received.size() - bodyAt >= bodyBytes) {
                    request = HttpRequestText{std::move(head), received.substr(bodyAt, bodyBytes)};
                    return true;
                }
            }
            return !more;
        });
        return request;
    }

#if BE_WITH_REMOTE_CONTROL

    struct LoopbackHttpOptions {
        /// False for a case whose client may leave before it has sent the whole request
        bool requireRequest = true;
    };

    /// Takes one connection on a loopback port, reads its request and sends `answer`; with an empty one it says nothing and waits until the client
    /// leaves. A request that did not come whole gets no answer and fails the test, unless the options do not require it
    class LoopbackHttpServer {
    public:
        explicit LoopbackHttpServer(String answer, LoopbackHttpOptions options = {}) : _answer(std::move(answer)), _options(options) {
            auto listener = Socket::Listen(0);
            EXPECT_TRUE(listener.has_value());
            if (listener) {
                _listener = std::move(*listener);
            }
            _thread = std::thread([this] { Serve(); });
        }

        ~LoopbackHttpServer() {
            Join();
        }

        [[nodiscard]] String Address() const {
            return Format("http://127.0.0.1:{}", _listener.GetLocalPort());
        }

        [[nodiscard]] bool Accepted() const {
            return _accepted;
        }

        /// Waits for the request to have arrived whole
        [[nodiscard]] bool WaitForRequest() const {
            return WaitUntil([&] { return _hasRequest.load(); });
        }

        /// Ends the server's thread and gives every byte it read of the request
        const String& Finish() {
            Join();
            return _received;
        }

    private:
        static constexpr std::chrono::milliseconds kSlice{20};

        void Serve() {
            Optional<Socket> peer;
            WaitUntil([&] {
                if (auto accepted = _listener.Accept(kSlice)) {
                    peer = std::move(*accepted);
                }
                return peer.has_value() || _stop.load();
            });
            if (peer) {
                _accepted = true;
                peer->SetReceiveTimeout(kSlice);
                // Stopping ends the read only once nothing is left to take
                _hasRequest = ReadHttpRequest(_received, [&](String& into) {
                                  Array<uint8_t, 4096> chunk;
                                  const auto received = peer->Receive(Span<uint8_t>(chunk.data(), chunk.size()));
                                  if (received) {
                                      into.append(reinterpret_cast<const char*>(chunk.data()), *received);
                                      return true;
                                  }
                                  return received.error() == SocketError::TimedOut && !_stop.load();
                              }).has_value();
            }
            if (!_hasRequest) {
                if (_options.requireRequest) {
                    ADD_FAILURE() << "no whole request, read: " << _received.c_str();
                }
                return;
            }
            if (!_answer.empty()) {
                EXPECT_TRUE(peer->SendAll(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(_answer.data()), _answer.size())));
                peer->ShutdownBoth();
                return;
            }
            WaitUntil([&] {
                Array<uint8_t, 64> sink;
                const auto received = peer->Receive(Span<uint8_t>(sink.data(), sink.size()));
                return (!received && received.error() != SocketError::TimedOut) || _stop.load();
            });
        }

        void Join() {
            _stop = true;
            if (_thread.joinable()) {
                _thread.join();
            }
        }

        Socket _listener;
        String _answer;
        LoopbackHttpOptions _options;
        String _received;
        std::atomic<bool> _accepted{false};
        std::atomic<bool> _hasRequest{false};
        std::atomic<bool> _stop{false};
        std::thread _thread;
    };

#endif  // BE_WITH_REMOTE_CONTROL

}  // namespace BECore::Tests
