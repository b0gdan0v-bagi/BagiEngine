#include <BECore/Time/FrameWake.h>
#include <Common/FakeArtGenGpuServer.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/Wait.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>
#include <gtest/gtest.h>
#if BE_WITH_REMOTE_CONTROL
#include <BECore/Utils/StringUtils.h>
#include <RemoteControl/Socket.h>
#include <atomic>
#include <thread>
#endif

namespace BECore::Tests {

    namespace {

        ArtGenGpuRequest Request(StringView address, StringView path, uint32_t tag = 1) {
            ArtGenGpuRequest request;
            request.tag = tag;
            request.address = String(address);
            request.path = String(path);
            request.token = TodoSecret(String(kArtGenGpuTestToken));
            return request;
        }

#if BE_WITH_REMOTE_CONTROL

        constexpr std::chrono::milliseconds kSlice{20};
        /// Below the transport's own deadline, so only a cancel can end a wait within it
        constexpr std::chrono::seconds kEndedEarlierThan{20};

        /// Takes one connection on a loopback port, keeps the request and sends `answer`; with an empty one it waits until the client leaves
        class LoopbackServer {
        public:
            explicit LoopbackServer(String answer) : _answer(std::move(answer)) {
                auto listener = Socket::Listen(0);
                EXPECT_TRUE(listener.has_value());
                if (listener) {
                    _listener = std::move(*listener);
                }
                _thread = std::thread([this] { Serve(); });
            }

            ~LoopbackServer() {
                Join();
            }

            [[nodiscard]] String Address() const {
                return Format("http://127.0.0.1:{}", _listener.GetLocalPort());
            }

            /// Waits for the request to have arrived whole
            [[nodiscard]] bool WaitForRequest() const {
                return WaitUntil([&] { return _hasRequest.load(); });
            }

            /// The request, once the server's thread is over
            const String& Finish() {
                Join();
                return _request;
            }

        private:
            void Serve() {
                Optional<Socket> peer;
                WaitUntil([&] {
                    if (auto accepted = _listener.Accept(kSlice)) {
                        peer = std::move(*accepted);
                    }
                    return peer.has_value() || _stop.load();
                });
                if (!peer) {
                    return;
                }
                peer->SetReceiveTimeout(kSlice);
                Array<uint8_t, 4096> chunk;
                bool closed = false;
                const auto read = [&] {
                    const auto received = peer->Receive(Span<uint8_t>(chunk.data(), chunk.size()));
                    if (received) {
                        _request.append(reinterpret_cast<const char*>(chunk.data()), *received);
                        closed = *received == 0;
                    } else if (received.error() != SocketError::TimedOut) {
                        closed = true;
                    }
                };
                WaitUntil([&] {
                    read();
                    return closed || IsWhole();
                });
                _hasRequest = true;
                if (!_answer.empty()) {
                    EXPECT_TRUE(peer->SendAll(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(_answer.data()), _answer.size())));
                    peer->ShutdownBoth();
                    return;
                }
                WaitUntil([&] {
                    Array<uint8_t, 64> sink;
                    const auto received = peer->Receive(Span<uint8_t>(sink.data(), sink.size()));
                    return (received && *received == 0) || (!received && received.error() != SocketError::TimedOut) || _stop.load();
                });
            }

            [[nodiscard]] bool IsWhole() const {
                const size_t headEnd = _request.find("\r\n\r\n");
                if (headEnd == String::npos) {
                    return false;
                }
                constexpr StringView kLength = "Content-Length: ";
                const size_t at = _request.find(kLength.data(), 0, kLength.size());
                size_t bodyBytes = 0;
                if (at != String::npos && at < headEnd) {
                    const size_t start = at + kLength.size();
                    bodyBytes = StringUtils::ParseNumber<size_t>(_request.substr(start, _request.find('\r', start) - start)).value_or(0);
                }
                return _request.size() >= headEnd + 4 + bodyBytes;
            }

            void Join() {
                _stop = true;
                if (_thread.joinable()) {
                    _thread.join();
                }
            }

            Socket _listener;
            String _answer;
            String _request;
            std::atomic<bool> _hasRequest{false};
            std::atomic<bool> _stop{false};
            std::thread _thread;
        };

        String Http(StringView status, StringView body) {
            String answer = Format("HTTP/1.1 {}\r\nContent-Length: {}\r\n\r\n", status, body.size());
            answer.append(body.data(), body.size());
            return answer;
        }

        ArtGenGpuReply Wait(IArtGenGpuTransport& transport) {
            Optional<ArtGenGpuReply> reply;
            EXPECT_TRUE(WaitUntil([&] {
                reply = transport.TakeReply();
                return reply.has_value();
            }));
            return reply.value_or(ArtGenGpuReply{});
        }

        bool Holds(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

#endif  // BE_WITH_REMOTE_CONTROL

    }  // namespace

#if BE_WITH_REMOTE_CONTROL

    TEST(ArtGenGpuTransportTest, ARequestCarriesTheTokenAndTheReplyWakesTheMainLoop) {
        LoopbackServer server(Http("200 OK", R"({"machine": {"state": "online"}})"));
        const UniquePtr<IArtGenGpuTransport> transport = MakeArtGenGpuTransport();
        FrameWake::Consume();
        transport->Start(Request(server.Address(), kArtGenGpuStatusPath, 7));

        const ArtGenGpuReply reply = Wait(*transport);
        EXPECT_EQ(reply.tag, 7u);
        EXPECT_EQ(reply.status, 200);
        EXPECT_EQ(reply.failure, ArtGenGpuFailure::None);
        EXPECT_EQ(Require(ReadArtGenGpuStatus(reply.body)).machine, ArtGenGpuMachine::Online);
        EXPECT_TRUE(WaitUntil([] { return FrameWake::IsRequested(); }));

        const String& request = server.Finish();
        EXPECT_TRUE(Holds(request, "GET /api/art/v1/status HTTP/1.1\r\n")) << request.c_str();
        EXPECT_TRUE(Holds(request, Format("Authorization: Bearer {}\r\n", kArtGenGpuTestToken))) << request.c_str();
    }

    TEST(ArtGenGpuTransportTest, APostSendsItsBodyAndARefusalIsAnAnswer) {
        LoopbackServer server(Http("422 Unprocessable Entity", R"({"detail": "no such preset"})"));
        const UniquePtr<IArtGenGpuTransport> transport = MakeArtGenGpuTransport();
        ArtGenGpuRequest request = Request(server.Address(), kArtGenGpuOrdersPath);
        request.method = ArtGenGpuMethod::Post;
        request.body = R"({"key":"k"})";
        transport->Start(std::move(request));

        const ArtGenGpuReply reply = Wait(*transport);
        EXPECT_EQ(reply.status, 422);
        EXPECT_EQ(ReadArtGenGpuRefusal(reply.body), "no such preset");

        const String& sent = server.Finish();
        EXPECT_TRUE(Holds(sent, "Content-Type: application/json\r\n")) << sent.c_str();
        EXPECT_TRUE(StringView(sent).ends_with("\r\n\r\n{\"key\":\"k\"}")) << sent.c_str();
    }

    TEST(ArtGenGpuTransportTest, TheBytesOfAFileComeAsTheyAre) {
        constexpr char kBytes[] = "\x89PNG\r\n\x1a\n\0\0\xff";
        const StringView file(kBytes, sizeof(kBytes) - 1);
        LoopbackServer server(Http("200 OK", file));
        const UniquePtr<IArtGenGpuTransport> transport = MakeArtGenGpuTransport();
        ArtGenGpuRequest request = Request(server.Address(), ArtGenGpuFilePath("o1", 0));
        request.content = ArtGenGpuContent::File;
        transport->Start(std::move(request));

        const ArtGenGpuReply reply = Wait(*transport);
        EXPECT_EQ(StringView(reply.body), file);
    }

    TEST(ArtGenGpuTransportTest, NobodyListeningIsOffline) {
        String address;
        {
            auto listener = Socket::Listen(0);
            ASSERT_TRUE(listener.has_value());
            address = Format("http://127.0.0.1:{}", listener->GetLocalPort());
        }
        const UniquePtr<IArtGenGpuTransport> transport = MakeArtGenGpuTransport();
        transport->Start(Request(address, kArtGenGpuStatusPath));

        const ArtGenGpuReply reply = Wait(*transport);
        EXPECT_EQ(reply.failure, ArtGenGpuFailure::Offline);
        EXPECT_EQ(reply.status, 0);
        EXPECT_FALSE(Holds(reply.text, kArtGenGpuTestToken));
    }

    TEST(ArtGenGpuTransportTest, ACancelEndsTheRequestInFlight) {
        LoopbackServer server{String()};
        const UniquePtr<IArtGenGpuTransport> transport = MakeArtGenGpuTransport();
        transport->Start(Request(server.Address(), kArtGenGpuStatusPath));
        ASSERT_TRUE(server.WaitForRequest());
        transport->Cancel();
        EXPECT_EQ(Wait(*transport).failure, ArtGenGpuFailure::Cancelled);
    }

    TEST(ArtGenGpuTransportTest, DestructionEndsTheRequestInFlight) {
        LoopbackServer server{String()};
        UniquePtr<IArtGenGpuTransport> transport = MakeArtGenGpuTransport();
        transport->Start(Request(server.Address(), kArtGenGpuStatusPath));
        ASSERT_TRUE(server.WaitForRequest());
        const auto started = std::chrono::steady_clock::now();
        transport.reset();
        EXPECT_LT(std::chrono::steady_clock::now() - started, kEndedEarlierThan);
    }

#endif  // BE_WITH_REMOTE_CONTROL

    TEST(ArtGenGpuTransportTest, TheFakeServerAnswersTheContract) {
        FakeArtGenGpuServer server;
        server.Answer(ArtGenGpuMethod::Post, kArtGenGpuOrdersPath, 200, R"({"id": "o1"})");

        server.Start(Request("https://build.example.org", kArtGenGpuOrdersPath));
        EXPECT_EQ(Require(server.TakeReply()).status, 404);

        ArtGenGpuRequest post = Request("https://build.example.org", kArtGenGpuOrdersPath, 2);
        post.method = ArtGenGpuMethod::Post;
        post.body = WriteArtGenGpuNewOrder({"k", "chess", "coin", 1, "artgen-order: 1\n{}\n"});
        server.Start(post);
        const ArtGenGpuReply reply = Require(server.TakeReply());
        EXPECT_EQ(reply.tag, 2u);
        EXPECT_EQ(Require(ReadArtGenGpuOrderId(reply.body)), "o1");

        post.token = TodoSecret(String("other"));
        server.Start(std::move(post));
        EXPECT_EQ(Require(server.TakeReply()).status, 401);
    }

}  // namespace BECore::Tests
