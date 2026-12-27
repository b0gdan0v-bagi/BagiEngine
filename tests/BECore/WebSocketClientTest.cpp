#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Tls/FakeTlsStream.h>
#include <BECore/WebSocketTestClient.h>
#include <Common/AllocCheck.h>
#include <RemoteControl/WebSocketClient.h>
#include <RemoteControl/WebSocketHandshake.h>
#include <RemoteControl/WebSocketListener.h>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;

        constexpr std::chrono::milliseconds kShortWait{100};
        constexpr std::chrono::milliseconds kShortTimeout{200};
        constexpr std::chrono::seconds kNeverTimeout{60};  // a timeout the test must not wait for: the thing under test has to end earlier

        /// A client and the events it produced, polled the way a game does it
        struct Session {
            WebSocketClient client;
            Vector<WebSocketClientEvent> events;

            void Pump() {
                WebSocketClientEvent event;
                while (client.PollEvent(event)) {
                    events.push_back(std::move(event));
                }
            }

            [[nodiscard]] size_t Count(WebSocketClientEventKind kind) const {
                return static_cast<size_t>(std::count_if(events.begin(), events.end(), [kind](const WebSocketClientEvent& event) { return event.kind == kind; }));
            }

            bool WaitForCount(WebSocketClientEventKind kind, size_t count, std::chrono::milliseconds limit = kClientWaitLimit) {
                return WaitUntil([this] { Pump(); }, [&] { return Count(kind) >= count; }, limit);
            }

            bool WaitForOpened() {
                return WaitForCount(WebSocketClientEventKind::Opened, 1);
            }

            bool WaitForClosed() {
                return WaitForCount(WebSocketClientEventKind::Closed, 1);
            }

            [[nodiscard]] const WebSocketClientEvent& Closed() const {
                for (const WebSocketClientEvent& event : events) {
                    if (event.kind == WebSocketClientEventKind::Closed) {
                        return event;
                    }
                }
                ADD_FAILURE() << "no Closed event";
                static const WebSocketClientEvent none;
                return none;
            }

            [[nodiscard]] Vector<String> Texts() const {
                Vector<String> texts;
                for (const WebSocketClientEvent& event : events) {
                    if (event.kind == WebSocketClientEventKind::Text) {
                        texts.push_back(event.text);
                    }
                }
                return texts;
            }

            /// Waits for Closed and then checks that nothing more happened: it is the only one and the last. Call it through ASSERT_NO_FATAL_FAILURE
            void ExpectSingleClosed() {
                ASSERT_TRUE(WaitForClosed());
                const auto until = std::chrono::steady_clock::now() + kShortWait;
                while (std::chrono::steady_clock::now() < until) {
                    Pump();
                    std::this_thread::sleep_for(1ms);
                }
                EXPECT_EQ(Count(WebSocketClientEventKind::Closed), 1u);
                EXPECT_EQ(events.back().kind, WebSocketClientEventKind::Closed) << "Closed has to be the last event";
            }
        };

        /// A hand-written server: a listening socket that accepts one connection and speaks the bytes the test tells it to
        class ScriptedServer {
        public:
            ScriptedServer() {
                auto listener = Socket::Listen(0);
                EXPECT_TRUE(listener.has_value());
                if (listener) {
                    _listener = std::move(*listener);
                }
            }

            [[nodiscard]] uint16_t GetPort() const {
                return _listener.GetLocalPort();
            }

            [[nodiscard]] String Url(const String& path = "/") const {
                return Format("ws://127.0.0.1:{}{}", GetPort(), path);
            }

            /// A `wss://` address of this server; @p host is the name in it (localhost reaches the same loopback)
            [[nodiscard]] String TlsUrl(const String& host = "127.0.0.1", const String& path = "/") const {
                return Format("wss://{}:{}{}", host, GetPort(), path);
            }

            /// Takes the connection of the client (no byte is read)
            bool AcceptConnection() {
                auto accepted = _listener.Accept(kClientWaitLimit);
                if (!accepted) {
                    ADD_FAILURE() << "no client connected";
                    return false;
                }
                _peer = std::move(*accepted);
                _peer.SetReceiveTimeout(5ms);
                return true;
            }

            /// The server's end of the fake TLS handshake (FakeTlsStream.h): from here on every byte is masked both ways when the
            /// client was accepted; @p rejectReason refuses it. What the hello said is in TlsHello()
            bool FakeTlsHandshake(const String& rejectReason = {}) {
                _fakeTls = _tlsHello.Handshake(_peer, rejectReason);
                _peer.SetReceiveTimeout(5ms);  // the handshake changed it
                return _fakeTls;
            }

            [[nodiscard]] const FakeTlsServerSide& TlsHello() const {
                return _tlsHello;
            }

            /// Takes the connection of the client and reads its opening request; the head is in Request()
            bool AcceptAndReadRequest() {
                return AcceptConnection() && ReadRequest();
            }

            /// Reads the opening request (after the fake TLS handshake, when there is one)
            bool ReadRequest() {
                const bool read = WaitUntil({}, [&] {
                    Fill();
                    return _reader.Buffered().find("\r\n\r\n") != String::npos;
                });
                if (!read) {
                    ADD_FAILURE() << "no request head";
                    return false;
                }
                String& buffered = _reader.Buffered();
                const size_t end = buffered.find("\r\n\r\n") + 4;
                _request = buffered.substr(0, end);
                buffered.erase(0, end);
                return true;
            }

            [[nodiscard]] const String& Request() const {
                return _request;
            }

            /// The value of the request header @p name ("" when there is none)
            [[nodiscard]] String RequestHeader(const String& name) const {
                const String needle = Format("\r\n{}: ", name);
                const size_t at = _request.find(needle);
                if (at == String::npos) {
                    return {};
                }
                const size_t start = at + needle.size();
                return _request.substr(start, _request.find("\r\n", start) - start);
            }

            [[nodiscard]] String AcceptResponse(const String& acceptValue) const {
                return Format("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: {}\r\n\r\n", acceptValue);
            }

            /// The right answer to the request that was read; @p extraBytes follow it in the same send
            void Accept(const String& extraBytes = "") {
                const String key = RequestHeader("Sec-WebSocket-Key");
                const String accept = ComputeAcceptKey(key);
                SendRaw(Format("{}{}", AcceptResponse(accept), extraBytes));
            }

            void SendRaw(const String& bytes) {
                Send(Vector<uint8_t>(bytes.data(), bytes.data() + bytes.size()));
            }

            void SendFrame(uint8_t opcode, const String& payload, Optional<WebSocketMask> mask = std::nullopt) {
                Send(EncodeFrame(opcode, Span<const uint8_t>(reinterpret_cast<const uint8_t*>(payload.data()), payload.size()), mask));
            }

            void SendText(const String& text) {
                SendFrame(WebSocketOpcode::kText, text);
            }

            void SendClose(uint16_t code, const String& reason) {
                Send(EncodeCloseFrame(code, reason));
            }

            /// The next frame of the client (masked frames are expected; the key is kept), nullopt when none came in @p limit
            Optional<RawFrame> ReadFrame(std::chrono::milliseconds limit = kClientWaitLimit) {
                Optional<RawFrame> frame;
                WaitUntil(
                    {},
                    [&] {
                        Fill();
                        frame = _reader.Parse();
                        return frame.has_value();
                    },
                    limit);
                return frame;
            }

            /// True when the client ended the connection (everything it sent before was read)
            bool WaitForEndOfStream() {
                return WaitUntil({}, [&] {
                    Fill();
                    return _reader.HasEnded();
                });
            }

            void Drop() {
                _peer.ShutdownBoth();
                _peer.Close();
            }

            /// Everything sent to the client so far, the handshake included: what its GetBytesReceived() reaches once it has read it all
            [[nodiscard]] uint64_t BytesSent() const {
                return _bytesSent;
            }

        private:
            void Send(Vector<uint8_t> bytes) {
                if (_fakeTls) {
                    FakeTlsMask(bytes.data(), bytes.size());
                }
                EXPECT_TRUE(_peer.SendAll(Span<const uint8_t>(bytes.data(), bytes.size())));
                _bytesSent += bytes.size();
            }

            void Fill() {
                _reader.Fill(_peer, [this](uint8_t* data, size_t size) {
                    if (_fakeTls) {
                        FakeTlsMask(data, size);
                    }
                });
            }

            Socket _listener;
            Socket _peer;
            RawFrameReader _reader;
            String _request;
            bool _fakeTls = false;  // the fake handshake was accepted: the bytes are masked both ways
            FakeTlsServerSide _tlsHello;
            uint64_t _bytesSent = 0;
        };

        /// A real WebSocketListener that echoes every text and counts what happened
        class EchoServer {
        public:
            explicit EchoServer(WebSocketListenerSettings settings = {}) {
                WebSocketHandler handler;
                handler.onOpen = [this](const WebSocketHandler::ConnectionPtr& connection) {
                    std::lock_guard<std::mutex> lock(_mutex);
                    _connections.push_back(connection);
                    ++_opened;
                };
                handler.onMessage = [this](const WebSocketHandler::ConnectionPtr& connection, WebSocketMessageView message) {
                    connection->QueueText(message.GetText());
                    return true;
                };
                handler.onClosed = [this](const WebSocketHandler::ConnectionPtr&) {
                    std::lock_guard<std::mutex> lock(_mutex);
                    ++_closed;
                };
                _listener = MakeUnique<WebSocketListener>(std::move(settings), std::move(handler));
                const auto port = _listener->Start(0);
                EXPECT_TRUE(port.has_value());
                _port = port.value_or(0);
            }

            ~EchoServer() {
                _listener->Stop();
            }

            [[nodiscard]] String Url() const {
                return Format("ws://127.0.0.1:{}/rooms", _port);
            }

            [[nodiscard]] uint16_t GetPort() const {
                return _port;
            }

            [[nodiscard]] int Opened() const {
                std::lock_guard<std::mutex> lock(_mutex);
                return _opened;
            }

            [[nodiscard]] int Closed() const {
                std::lock_guard<std::mutex> lock(_mutex);
                return _closed;
            }

            [[nodiscard]] WebSocketHandler::ConnectionPtr Connection(size_t index) const {
                std::lock_guard<std::mutex> lock(_mutex);
                return index < _connections.size() ? _connections[index] : WebSocketHandler::ConnectionPtr();
            }

            void Stop() {
                _listener->Stop();
            }

        private:
            UniquePtr<WebSocketListener> _listener;
            uint16_t _port = 0;
            mutable std::mutex _mutex;
            int _opened = 0;
            int _closed = 0;
            Vector<WebSocketHandler::ConnectionPtr> _connections;
        };

        [[nodiscard]] WebSocketClientSettings QuickSettings() {
            WebSocketClientSettings settings;
            settings.closeTimeout = kNeverTimeout;  // a late writer thread must not lose the close frame
            return settings;
        }

        /// Settings that reach a `wss://` server through the fake backend of FakeTlsStream.h
        [[nodiscard]] WebSocketClientSettings FakeTlsSettings() {
            WebSocketClientSettings settings = QuickSettings();
            settings.tls.factory = FakeTlsFactory();
            return settings;
        }

        /// Walks a server through the fake TLS handshake and the opening request of the client that was opened on it
        [[nodiscard]] bool AcceptFakeTlsAndRequest(ScriptedServer& server) {
            return server.AcceptConnection() && server.FakeTlsHandshake() && server.ReadRequest();
        }

    }  // namespace

    TEST(WebSocketClientTest, MessageLimitDefaultsToTheTransportDefault) {
        EXPECT_EQ(WebSocketClientSettings{}.maxMessageBytes, kWebSocketDefaultMaxMessageBytes);
    }

    TEST(WebSocketClientTest, ExchangesTextWithARealServerInOrder) {
        EchoServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
        ASSERT_TRUE(session.WaitForOpened());
        EXPECT_TRUE(session.client.IsOpen());
        EXPECT_EQ(session.events.front().kind, WebSocketClientEventKind::Opened);

        constexpr int kCount = 100;
        for (int i = 0; i < kCount; ++i) {
            const String text = Format("message {}", i);
            ASSERT_TRUE(session.client.SendText(text));
        }
        ASSERT_TRUE(session.WaitForCount(WebSocketClientEventKind::Text, kCount));

        const Vector<String> texts = session.Texts();
        ASSERT_EQ(texts.size(), static_cast<size_t>(kCount));
        for (int i = 0; i < kCount; ++i) {
            EXPECT_EQ(texts[static_cast<size_t>(i)], Format("message {}", i));
        }
        EXPECT_GT(session.client.GetBytesReceived(), 0u);
    }

    TEST(WebSocketClientTest, AMegabyteAfterSmallMessagesArrivesIntactAndInOrder) {
        constexpr size_t kBig = 1024 * 1024;
        constexpr size_t kLimit = 4 * kBig;  // room for the frame and the echo of the big message
        WebSocketListenerSettings serverSettings;
        serverSettings.maxMessageBytes = kLimit;
        serverSettings.maxOutboxBytes = kLimit;
        EchoServer server(std::move(serverSettings));
        Session session;
        WebSocketClientSettings settings = QuickSettings();
        settings.maxMessageBytes = kLimit;
        settings.maxOutboxBytes = kLimit;
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(session.WaitForOpened());

        // The writer's buffer grows for the big frame and is reused after it: the frames before and after must not leak into each other
        constexpr int kSmall = 100;
        for (int i = 0; i < kSmall; ++i) {
            ASSERT_TRUE(session.client.SendText(Format("small {}", i)));
        }
        String big(kBig, 'a');
        for (size_t i = 0; i < big.size(); ++i) {
            big[i] = static_cast<char>('a' + i % 26);
        }
        ASSERT_TRUE(session.client.SendText(big));
        ASSERT_TRUE(session.client.SendText("last"));
        ASSERT_TRUE(session.WaitForCount(WebSocketClientEventKind::Text, kSmall + 2));

        const Vector<String> texts = session.Texts();
        ASSERT_EQ(texts.size(), static_cast<size_t>(kSmall) + 2);
        for (int i = 0; i < kSmall; ++i) {
            EXPECT_EQ(texts[static_cast<size_t>(i)], Format("small {}", i));
        }
        EXPECT_TRUE(texts[kSmall] == big) << "the 1 MiB message was changed on the way";
        EXPECT_EQ(texts[kSmall + 1], "last");
    }

    TEST(WebSocketClientTest, TheRequestHasTheRightFormAndNoOriginByDefault) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url("/rooms?lang=en").c_str()).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());

        EXPECT_TRUE(StringView(server.Request()).starts_with("GET /rooms?lang=en HTTP/1.1\r\n"));
        EXPECT_EQ(server.RequestHeader("Host"), Format("127.0.0.1:{}", server.GetPort()));
        EXPECT_EQ(server.RequestHeader("Sec-WebSocket-Version"), "13");
        EXPECT_EQ(server.RequestHeader("Origin"), "");
        EXPECT_EQ(server.Request().find("Origin"), String::npos);
    }

    TEST(WebSocketClientTest, BytesThatCameWithTheHandshakeAreRead) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());

        const Vector<uint8_t> frame = EncodeTextFrame("first");
        server.Accept(String(reinterpret_cast<const char*>(frame.data()), frame.size()));
        ASSERT_TRUE(session.WaitForCount(WebSocketClientEventKind::Text, 1));
        EXPECT_EQ(session.Texts().front(), "first");
    }

    TEST(WebSocketClientTest, EveryFrameIsMaskedWithAFreshKey) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        constexpr int kCount = 16;
        for (int i = 0; i < kCount; ++i) {
            ASSERT_TRUE(session.client.SendText("hello"));
        }
        Set<uint32_t> keys;
        for (int i = 0; i < kCount; ++i) {
            const auto frame = server.ReadFrame();
            ASSERT_TRUE(frame.has_value());
            EXPECT_EQ(frame->opcode, WebSocketOpcode::kText);
            EXPECT_TRUE(frame->masked);
            EXPECT_EQ(frame->payload, "hello");
            keys.insert(static_cast<uint32_t>(frame->key[0]) << 24 | static_cast<uint32_t>(frame->key[1]) << 16 | static_cast<uint32_t>(frame->key[2]) << 8 | frame->key[3]);
        }
        EXPECT_GT(keys.size(), 1u) << "16 frames with one key";
    }

    TEST(WebSocketClientTest, ThePingOfTheServerIsAnsweredWithAMaskedPong) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        server.SendFrame(WebSocketOpcode::kPing, "are you there");
        const auto pong = server.ReadFrame();
        ASSERT_TRUE(pong.has_value());
        EXPECT_EQ(pong->opcode, WebSocketOpcode::kPong);
        EXPECT_TRUE(pong->masked);
        EXPECT_EQ(pong->payload, "are you there");
        EXPECT_TRUE(session.client.IsOpen());
        EXPECT_EQ(session.Count(WebSocketClientEventKind::Text), 0u);
    }

    TEST(WebSocketClientTest, TheCloseOfTheServerIsEchoedAndReported) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        server.SendText("last words");
        server.SendClose(WebSocketCloseCode::kGoingAway, "restarting");
        const auto echo = server.ReadFrame();
        ASSERT_TRUE(echo.has_value());
        EXPECT_EQ(echo->opcode, WebSocketOpcode::kClose);
        EXPECT_EQ(CloseCodeOf(*echo), WebSocketCloseCode::kGoingAway);

        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kGoingAway);
        EXPECT_EQ(session.Closed().reason, "restarting");
        EXPECT_EQ(session.Texts(), Vector<String>{"last words"}) << "a message that arrived before the close is delivered before Closed";
        EXPECT_FALSE(session.client.IsOpen());
        EXPECT_TRUE(server.WaitForEndOfStream());
    }

    TEST(WebSocketClientTest, CloseOfTheClientEndsCleanlyAgainstARealServer) {
        EchoServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
        ASSERT_TRUE(session.WaitForOpened());

        EXPECT_TRUE(session.client.SendText("one"));
        session.client.Close(WebSocketCloseCode::kNormal, "done");
        EXPECT_FALSE(session.client.IsOpen());
        EXPECT_FALSE(session.client.SendText("too late"));

        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kNormal);
        EXPECT_EQ(session.Closed().reason, "done");
        EXPECT_TRUE(WaitUntil({}, [&] { return server.Closed() == 1; })) << "the server saw the connection end";
        EXPECT_EQ(session.Texts(), Vector<String>{"one"}) << "what was sent before the close is delivered and answered";
    }

    TEST(WebSocketClientTest, CloseSendsTheCodeAndWaitsOnlyCloseTimeoutForAnAnswer) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings = QuickSettings();
        settings.closeTimeout = kShortTimeout;
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        session.client.Close(4000, "bye");
        const auto frame = server.ReadFrame();
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->opcode, WebSocketOpcode::kClose);
        EXPECT_EQ(CloseCodeOf(*frame), 4000);
        EXPECT_EQ(frame->payload.substr(2), "bye");

        // The server stays silent: the connection is aborted after closeTimeout
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, 4000);
        EXPECT_TRUE(server.WaitForEndOfStream());
    }

    TEST(WebSocketClientTest, TheAnswerToOurCloseCompletesTheHandshake) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings;
        settings.closeTimeout = kNeverTimeout;  // the answer has to end it, not the timeout
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        session.client.Close();
        ASSERT_TRUE(server.ReadFrame().has_value());
        server.SendClose(WebSocketCloseCode::kNormal, "");
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kNormal);
    }

    TEST(WebSocketClientTest, TheEndOfCloseIsKeptWhenTheServerAnswersAtOnceWithAnotherCode) {
        // A pin, not a reproduction: Close() records its end in the critical section that queues the close frame, so
        // the answer cannot be read before the end is set. The window cannot be hit on the code as it is; moving the
        // end after the push is what this case is for
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings;
        settings.closeTimeout = kNeverTimeout;  // the answer has to end it, not the timeout
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        session.client.Close(4000, "bye");
        const auto frame = server.ReadFrame();
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(CloseCodeOf(*frame), 4000);
        server.SendClose(WebSocketCloseCode::kGoingAway, "server answer");
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, 4000);
        EXPECT_EQ(session.Closed().reason, "bye");
    }

    TEST(WebSocketClientTest, ADroppedConnectionIsClosed1006Once) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        server.Drop();
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
        EXPECT_FALSE(session.Closed().reason.empty());
        EXPECT_FALSE(session.client.IsOpen());
        EXPECT_FALSE(session.client.SendText("anybody there"));
    }

    TEST(WebSocketClientTest, AServerThatIsStoppedEndsTheConnection) {
        EchoServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
        ASSERT_TRUE(session.WaitForOpened());

        server.Stop();
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
    }

    TEST(WebSocketClientTest, AConnectionRefusedIsClosed) {
        uint16_t port = 0;
        {
            auto listener = Socket::Listen(0);
            ASSERT_TRUE(listener.has_value());
            port = listener->GetLocalPort();
        }  // the port is free again, nobody listens
        Session session;
        const String url = Format("ws://127.0.0.1:{}", port);
        ASSERT_TRUE(session.client.Open(url.c_str()).has_value());
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
        EXPECT_NE(session.Closed().reason.find(ToString(port)), String::npos) << "the reason names the port";
        EXPECT_EQ(session.Count(WebSocketClientEventKind::Opened), 0u);
    }

    TEST(WebSocketClientTest, AnAnswerThatIsNotAHandshakeIsClosedWithAReason) {
        struct Case {
            const char* name;
            String (*response)(const ScriptedServer&);  // the cases are captureless lambdas
            const char* expectedInReason;
        };
        const Vector<Case> cases = {
            {"wrong accept", [](const ScriptedServer& server) { return server.AcceptResponse("AAAAAAAAAAAAAAAAAAAAAAAAAAA="); }, "Accept"},
            {"not 101", [](const ScriptedServer&) { return String("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n"); }, "403"},
            {"not http", [](const ScriptedServer&) { return String("SSH-2.0-OpenSSH_9.0\r\n\r\n"); }, "HTTP"},
        };
        for (const Case& item : cases) {
            SCOPED_TRACE(item.name);
            ScriptedServer server;
            Session session;
            ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
            ASSERT_TRUE(server.AcceptAndReadRequest());
            server.SendRaw(item.response(server));
            ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
            EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
            EXPECT_NE(session.Closed().reason.find(item.expectedInReason), String::npos) << session.Closed().reason;
            EXPECT_EQ(session.Count(WebSocketClientEventKind::Opened), 0u);
            EXPECT_TRUE(server.WaitForEndOfStream()) << "the client leaves a server that refused it";
        }
    }

    TEST(WebSocketClientTest, ATooLongAnswerHeadIsRefused) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.SendRaw(Format("HTTP/1.1 101 Switching Protocols\r\nX-Padding: {}", String(kMaxHandshakeBytes + 100, 'a')));
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_NE(session.Closed().reason.find("too long"), String::npos);
    }

    TEST(WebSocketClientTest, AServerThatNeverAnswersTheHandshakeTimesOut) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings;
        settings.handshakeTimeout = 150ms;
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());  // and then it says nothing
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
        EXPECT_NE(session.Closed().reason.find("did not answer"), String::npos) << session.Closed().reason;
    }

    TEST(WebSocketClientTest, AMaskedFrameOfTheServerIsAProtocolError) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        server.SendFrame(WebSocketOpcode::kText, "masked", kClientMask);
        const auto close = server.ReadFrame();
        ASSERT_TRUE(close.has_value());
        EXPECT_EQ(close->opcode, WebSocketOpcode::kClose);
        EXPECT_EQ(CloseCodeOf(*close), WebSocketCloseCode::kProtocolError);
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kProtocolError);
        EXPECT_EQ(session.Count(WebSocketClientEventKind::Text), 0u);
    }

    TEST(WebSocketClientTest, AMessageOverTheLimitIsCloseWith1009) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings = QuickSettings();
        settings.maxMessageBytes = 100;
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        server.SendText(String(101, 'x'));
        const auto close = server.ReadFrame();
        ASSERT_TRUE(close.has_value());
        EXPECT_EQ(CloseCodeOf(*close), WebSocketCloseCode::kMessageTooBig);
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kMessageTooBig);
        EXPECT_EQ(session.Count(WebSocketClientEventKind::Text), 0u);
    }

    TEST(WebSocketClientTest, AMessageAtTheLimitPasses) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings;
        settings.maxMessageBytes = 100;
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());
        server.SendText(String(100, 'x'));
        ASSERT_TRUE(session.WaitForCount(WebSocketClientEventKind::Text, 1));
        EXPECT_EQ(session.Texts().front().size(), 100u);
    }

    TEST(WebSocketClientTest, ABinaryMessageIsClosedWith1003) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), QuickSettings()).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        server.SendFrame(WebSocketOpcode::kBinary, "\x01\x02");
        const auto close = server.ReadFrame();
        ASSERT_TRUE(close.has_value());
        EXPECT_EQ(CloseCodeOf(*close), WebSocketCloseCode::kUnsupportedData);
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kUnsupportedData);
    }

    TEST(WebSocketClientTest, AFullInboxStopsTheReaderAndPollingResumesIt) {
        constexpr int kMessages = 100;
        constexpr size_t kMessageBytes = 128 * 1024;  // 12.5 MiB in all: more than the socket buffers hold, so a stopped reader shows
        WebSocketListenerSettings serverSettings;
        serverSettings.maxOutboxBytes = 64 * 1024 * 1024;
        serverSettings.maxMessageBytes = 1024 * 1024;
        EchoServer server(serverSettings);
        Session session;
        WebSocketClientSettings settings;
        settings.maxInboxEvents = 4;
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(session.WaitForOpened());

        const auto connection = server.Connection(0);
        ASSERT_TRUE(connection != nullptr);
        for (int i = 0; i < kMessages; ++i) {
            const String text = Format("{}:{}", i, String(kMessageBytes, 'x'));
            ASSERT_TRUE(connection->QueueText(text));
        }

        // Nothing is polled: the reader stops after a few messages and the bytes it took stay far below what was sent
        uint64_t before = 0;
        ASSERT_TRUE(WaitUntil({}, [&] {
            const uint64_t now = session.client.GetBytesReceived();
            const bool steady = now > 0 && now == before;
            before = now;
            std::this_thread::sleep_for(100ms);
            return steady;
        }));
        EXPECT_LT(session.client.GetBytesReceived(), static_cast<uint64_t>(kMessages) * kMessageBytes / 2);

        // Taking the events lets it go on: every message arrives, in order
        ASSERT_TRUE(session.WaitForCount(WebSocketClientEventKind::Text, kMessages));
        const Vector<String> texts = session.Texts();
        for (int i = 0; i < kMessages; ++i) {
            EXPECT_TRUE(StringView(texts[static_cast<size_t>(i)]).starts_with(Format("{}:", i))) << "message " << i;
        }
    }

    TEST(WebSocketClientTest, AbortDuringTheHandshakeEndsAtOnce) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings;
        settings.handshakeTimeout = kNeverTimeout;
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());  // the reader now waits for an answer that never comes

        const auto started = std::chrono::steady_clock::now();
        session.client.Abort();
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_LT(std::chrono::steady_clock::now() - started, kNeverTimeout);
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
        EXPECT_TRUE(server.WaitForEndOfStream());
    }

    TEST(WebSocketClientTest, AbortBeforeTheConnectionIsMadeStillGivesOneClosed) {
        // The abort races with the connect: whichever side wins, one Closed comes
        for (int round = 0; round < 10; ++round) {
            ScriptedServer server;
            Session session;
            WebSocketClientSettings settings;
            settings.handshakeTimeout = kNeverTimeout;
            ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
            session.client.Abort();
            ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        }
    }

    TEST(WebSocketClientTest, AbortWhileOpenWakesTheBlockedRead) {
        EchoServer server;
        Session session;
        WebSocketClientSettings settings;
        settings.closeTimeout = kNeverTimeout;
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(session.WaitForOpened());

        session.client.Abort();
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
        EXPECT_FALSE(session.client.IsOpen());
        EXPECT_TRUE(WaitUntil({}, [&] { return server.Closed() == 1; }));
    }

    TEST(WebSocketClientTest, AbortWakesAReaderWaitingForRoomInTheInbox) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings;
        settings.maxInboxEvents = 1;
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        // The Opened event fills the inbox; the texts wait behind it. Once "a" has arrived the reader can only wait for room
        server.SendText("a");
        const uint64_t sentWithA = server.BytesSent();
        server.SendText("b");
        ASSERT_TRUE(WaitUntil({}, [&] { return session.client.GetBytesReceived() >= sentWithA; }));
        session.client.Abort();
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_TRUE(session.Texts().size() <= 1);
    }

    TEST(WebSocketClientTest, TheDestructorEndsAClientInEveryState) {
        {  // never opened
            WebSocketClient client;
        }
        {  // Open() refused (no backend) or a connect that fails
            WebSocketClient client;
            EXPECT_EQ(client.Open("wss://127.0.0.1:1/").has_value(), IsTlsSupported());
        }
        {  // connecting: the server accepts and says nothing
            ScriptedServer server;
            WebSocketClient client;
            WebSocketClientSettings settings;
            settings.handshakeTimeout = kNeverTimeout;
            ASSERT_TRUE(client.Open(server.Url().c_str(), std::move(settings)).has_value());
            ASSERT_TRUE(server.AcceptAndReadRequest());
        }
        {  // open, a read is blocked
            EchoServer server;
            Session session;
            WebSocketClientSettings settings;
            settings.closeTimeout = kNeverTimeout;
            ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
            ASSERT_TRUE(session.WaitForOpened());
        }
        {  // closing: our close frame is sent and the server never answers
            ScriptedServer server;
            Session session;
            WebSocketClientSettings settings;
            settings.closeTimeout = kNeverTimeout;
            ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
            ASSERT_TRUE(server.AcceptAndReadRequest());
            server.Accept();
            ASSERT_TRUE(session.WaitForOpened());
            session.client.Close();
            ASSERT_TRUE(server.ReadFrame().has_value());
        }
        {  // ended
            ScriptedServer server;
            Session session;
            ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
            ASSERT_TRUE(server.AcceptAndReadRequest());
            server.Accept();
            ASSERT_TRUE(session.WaitForOpened());
            server.Drop();
            ASSERT_TRUE(session.WaitForClosed());
        }
        {  // the reader waits for room in the inbox
            ScriptedServer server;
            WebSocketClient client;
            WebSocketClientSettings settings;
            settings.maxInboxEvents = 1;
            ASSERT_TRUE(client.Open(server.Url().c_str(), std::move(settings)).has_value());
            ASSERT_TRUE(server.AcceptAndReadRequest());
            server.Accept();
            server.SendText("a");
            const uint64_t sentWithA = server.BytesSent();
            server.SendText("b");
            ASSERT_TRUE(WaitUntil({}, [&] { return client.GetBytesReceived() >= sentWithA; })) << "the reader waits for room only once a text has arrived";
        }
    }

    TEST(WebSocketClientTest, OpenAgainAfterClosed) {
        EchoServer first;
        EchoServer second;
        Session session;
        ASSERT_TRUE(session.client.Open(first.Url().c_str()).has_value());
        ASSERT_TRUE(session.WaitForOpened());
        session.client.Close();
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        session.events.clear();

        ASSERT_TRUE(session.client.Open(second.Url().c_str()).has_value());
        ASSERT_TRUE(session.WaitForOpened());
        EXPECT_TRUE(session.client.IsOpen());
        ASSERT_TRUE(session.client.SendText("again"));
        ASSERT_TRUE(session.WaitForCount(WebSocketClientEventKind::Text, 1));
        EXPECT_EQ(session.Texts().front(), "again");
        EXPECT_EQ(second.Opened(), 1);

        session.client.Close();
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Count(WebSocketClientEventKind::Opened), 1u);
    }

    TEST(WebSocketClientTest, OpenAgainRightAfterAClosedWasTakenNeverFailsForTiming) {
        EchoServer server;
        Session session;
        for (int round = 0; round < 10; ++round) {
            session.events.clear();
            ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value()) << "round " << round;
            ASSERT_TRUE(session.WaitForOpened());
            session.client.Close();
            ASSERT_TRUE(session.WaitForClosed());
        }
    }

    TEST(WebSocketClientTest, OpenWhileAConnectionRunsIsRefused) {
        EchoServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
        const auto again = session.client.Open(server.Url().c_str());
        ASSERT_FALSE(again.has_value());
        ASSERT_TRUE(session.WaitForOpened());
        EXPECT_FALSE(session.client.Open(server.Url().c_str()).has_value());
        EXPECT_TRUE(session.client.IsOpen());
    }

    TEST(WebSocketClientTest, WssAndBadUrlsAreRefusedAtOnceWithoutEvents) {
        Session session;
        if (!IsTlsSupported()) {  // with a backend `wss://` is accepted and fails later (the TLS tests)
            const auto tls = session.client.Open("wss://example.com/rooms");
            ASSERT_FALSE(tls.has_value());
            EXPECT_TRUE(StringView(tls.error()).starts_with("tls_unsupported"));
        }

        for (const char* url : {"http://example.com", "ws://", "ws://host:99999", "ws://[::1]:80/", "ws://a b/"}) {
            SCOPED_TRACE(url);
            EXPECT_FALSE(session.client.Open(url).has_value());
        }
        session.Pump();
        EXPECT_TRUE(session.events.empty());
        EXPECT_FALSE(session.client.IsOpen());
    }

    TEST(WebSocketClientTest, SendTextNeedsAnOpenConnectionAndRespectsTheCap) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings;
        settings.maxOutboxBytes = 1024;
        EXPECT_FALSE(session.client.SendText("before open"));
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        EXPECT_FALSE(session.client.SendText("while connecting"));
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        EXPECT_TRUE(session.client.SendText("fits"));
        EXPECT_FALSE(session.client.SendText(String(2000, 'x').c_str())) << "one message over the cap of an empty queue is refused";
        EXPECT_TRUE(session.client.IsOpen()) << "and the connection stays";
        const auto frame = server.ReadFrame();
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->payload, "fits");
    }

    TEST(WebSocketClientTest, AServerThatDoesNotReadGetsTheConnectionDropped) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings;
        settings.maxOutboxBytes = 512 * 1024;
        ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(server.AcceptAndReadRequest());
        server.Accept();  // and from now on it reads nothing
        ASSERT_TRUE(session.WaitForOpened());

        // The socket buffers take some megabytes; then the writer blocks and the queue fills up to its cap
        const String text(100 * 1024, 'x');
        bool refused = false;
        for (int i = 0; i < 2000 && !refused; ++i) {
            refused = !session.client.SendText(text);
            if (!refused && i % 16 == 15) {
                std::this_thread::sleep_for(1ms);  // let the writer run, a queue that is merely not drained yet is no proof
            }
        }
        EXPECT_TRUE(refused);
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
        EXPECT_NE(session.Closed().reason.find("does not read"), String::npos) << session.Closed().reason;
    }

    TEST(WebSocketClientTest, TheOriginSettingReachesTheServersPolicy) {
        WebSocketListenerSettings serverSettings;
        serverSettings.policy.loopbackOnly = false;
        serverSettings.policy.allowedOrigins = {"https://game.example"};
        EchoServer server(serverSettings);

        {  // a page of the list
            Session session;
            WebSocketClientSettings settings;
            settings.origin = "https://game.example";
            ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
            EXPECT_TRUE(session.WaitForOpened());
        }
        {  // a program sends none and gets in
            Session session;
            ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
            EXPECT_TRUE(session.WaitForOpened());
        }
        {  // another page does not
            Session session;
            WebSocketClientSettings settings;
            settings.origin = "https://evil.example";
            ASSERT_TRUE(session.client.Open(server.Url().c_str(), std::move(settings)).has_value());
            ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
            EXPECT_NE(session.Closed().reason.find("403"), String::npos) << session.Closed().reason;
            EXPECT_EQ(session.Count(WebSocketClientEventKind::Opened), 0u);
        }
    }

    TEST(WebSocketClientTest, WssOverTheFakeBackendOpensAndExchangesText) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), FakeTlsSettings()).has_value());
        ASSERT_TRUE(AcceptFakeTlsAndRequest(server));
        EXPECT_EQ(server.RequestHeader("Host"), Format("127.0.0.1:{}", server.GetPort()));
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());
        EXPECT_TRUE(session.client.IsOpen());

        ASSERT_TRUE(session.client.SendText("to the server"));
        const auto frame = server.ReadFrame();
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->opcode, WebSocketOpcode::kText);
        EXPECT_TRUE(frame->masked);
        EXPECT_EQ(frame->payload, "to the server");

        server.SendText("to the client");
        server.SendText("and again");
        ASSERT_TRUE(session.WaitForCount(WebSocketClientEventKind::Text, 2));
        EXPECT_EQ(session.Texts(), (Vector<String>{"to the client", "and again"}));
    }

    TEST(WebSocketClientTest, PingPongAndTheCloseHandshakeWorkOverTheFakeBackend) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), FakeTlsSettings()).has_value());
        ASSERT_TRUE(AcceptFakeTlsAndRequest(server));
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        server.SendFrame(WebSocketOpcode::kPing, "are you there");
        const auto pong = server.ReadFrame();
        ASSERT_TRUE(pong.has_value());
        EXPECT_EQ(pong->opcode, WebSocketOpcode::kPong);
        EXPECT_EQ(pong->payload, "are you there");

        session.client.Close(WebSocketCloseCode::kNormal, "done");
        const auto close = server.ReadFrame();
        ASSERT_TRUE(close.has_value());
        EXPECT_EQ(close->opcode, WebSocketOpcode::kClose);
        EXPECT_EQ(CloseCodeOf(*close), WebSocketCloseCode::kNormal);
        server.SendClose(WebSocketCloseCode::kNormal, "");
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kNormal);
    }

    TEST(WebSocketClientTest, TheCloseOfTheServerEndsAWssConnection) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), FakeTlsSettings()).has_value());
        ASSERT_TRUE(AcceptFakeTlsAndRequest(server));
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());

        server.SendClose(WebSocketCloseCode::kGoingAway, "restart");
        const auto echoed = server.ReadFrame();
        ASSERT_TRUE(echoed.has_value());
        EXPECT_EQ(echoed->opcode, WebSocketOpcode::kClose);
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kGoingAway);
        EXPECT_EQ(session.Closed().reason, "restart");
    }

    TEST(WebSocketClientTest, ARejectedTlsHandshakeIsClosed1006WithTheReason) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), FakeTlsSettings()).has_value());
        ASSERT_TRUE(server.AcceptConnection());
        EXPECT_FALSE(server.FakeTlsHandshake("certificate is not trusted for 127.0.0.1"));
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
        EXPECT_NE(session.Closed().reason.find("certificate is not trusted for 127.0.0.1"), String::npos) << session.Closed().reason;
        EXPECT_EQ(session.Count(WebSocketClientEventKind::Opened), 0u);
        EXPECT_FALSE(session.client.IsOpen());
    }

    TEST(WebSocketClientTest, ATlsConnectionRefusedIsClosed1006) {
        uint16_t closedPort = 0;
        {
            ScriptedServer server;  // its port is free again when it is gone
            closedPort = server.GetPort();
        }
        Session session;
        ASSERT_TRUE(session.client.Open(Format("wss://127.0.0.1:{}/", closedPort).c_str(), FakeTlsSettings()).has_value());
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
        EXPECT_NE(session.Closed().reason.find(Format("127.0.0.1:{}", closedPort)), String::npos) << session.Closed().reason;
    }

    TEST(WebSocketClientTest, TheStreamGetsTheHostOfTheUrlAsItsServerName) {
        ScriptedServer server;
        Session session;
        ASSERT_TRUE(session.client.Open(server.TlsUrl("localhost").c_str(), FakeTlsSettings()).has_value());
        ASSERT_TRUE(AcceptFakeTlsAndRequest(server));
        EXPECT_EQ(server.TlsHello().serverName, "localhost");
        EXPECT_EQ(server.TlsHello().anchorCount, 0u);
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());
    }

    TEST(WebSocketClientTest, TheAdditionalTrustAnchorsReachTheStream) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings = FakeTlsSettings();
        settings.tls.additionalTrustAnchorsDer = {{0x30, 0x01}, {0x30, 0x02}, {0x30, 0x03}};
        ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(AcceptFakeTlsAndRequest(server));
        EXPECT_EQ(server.TlsHello().anchorCount, 3u);
        server.Accept();
        ASSERT_TRUE(session.WaitForOpened());
    }

    TEST(WebSocketClientTest, ATlsHandshakeThatNeverAnswersEndsAtTheHandshakeTimeout) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings = FakeTlsSettings();
        settings.handshakeTimeout = 150ms;
        settings.connectTimeout = kNeverTimeout;
        ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(server.AcceptConnection());  // and then it says nothing to the hello
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
        EXPECT_NE(session.Closed().reason.find("timed out"), String::npos) << session.Closed().reason;
    }

    // Run by hand on an idle machine: both limits below are real time
    TEST(WebSocketClientTest, DISABLED_TheTlsHandshakeAndTheOpeningRequestShareOneDeadline) {
        // The server finishes the TLS handshake after 1 s and then never answers the request. With the deadline of 1.2 s for both the
        // client gives up 0.2 s later; a second 1.2 s for the request would end it after 2.2 s
        constexpr auto kHandshakeTimeout = 1200ms;
        constexpr auto kTlsDelay = 1000ms;
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings = FakeTlsSettings();
        settings.handshakeTimeout = kHandshakeTimeout;
        const auto started = std::chrono::steady_clock::now();
        ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
        ASSERT_TRUE(server.AcceptConnection());
        std::this_thread::sleep_for(kTlsDelay);
        ASSERT_TRUE(server.FakeTlsHandshake());
        ASSERT_TRUE(server.ReadRequest());
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_LT(std::chrono::steady_clock::now() - started, kHandshakeTimeout + 700ms);
        EXPECT_NE(session.Closed().reason.find("did not answer"), String::npos) << session.Closed().reason;
    }

    TEST(WebSocketClientTest, AbortEndsAWssConnectionInEveryState) {
        {  // in the TLS handshake: the server accepted the connection and says nothing
            ScriptedServer server;
            Session session;
            WebSocketClientSettings settings = FakeTlsSettings();
            settings.handshakeTimeout = kNeverTimeout;
            ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
            ASSERT_TRUE(server.AcceptConnection());
            const auto started = std::chrono::steady_clock::now();
            session.client.Abort();
            ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
            EXPECT_LT(std::chrono::steady_clock::now() - started, kNeverTimeout);
            EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
            EXPECT_TRUE(server.WaitForEndOfStream());
        }
        {  // in the opening request: the TLS handshake is done
            ScriptedServer server;
            Session session;
            WebSocketClientSettings settings = FakeTlsSettings();
            settings.handshakeTimeout = kNeverTimeout;
            ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
            ASSERT_TRUE(AcceptFakeTlsAndRequest(server));
            session.client.Abort();
            ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
            EXPECT_TRUE(server.WaitForEndOfStream());
        }
        {  // open
            ScriptedServer server;
            Session session;
            WebSocketClientSettings settings = FakeTlsSettings();
            settings.closeTimeout = kNeverTimeout;
            ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
            ASSERT_TRUE(AcceptFakeTlsAndRequest(server));
            server.Accept();
            ASSERT_TRUE(session.WaitForOpened());
            session.client.Abort();
            ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
            EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
            EXPECT_TRUE(server.WaitForEndOfStream());
        }
        {  // before anything is accepted, racing with the connect
            for (int round = 0; round < 10; ++round) {
                ScriptedServer server;
                Session session;
                WebSocketClientSettings settings = FakeTlsSettings();
                settings.handshakeTimeout = kNeverTimeout;
                ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
                session.client.Abort();
                ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
            }
        }
    }

    TEST(WebSocketClientTest, TheDestructorEndsAWssClientInEveryState) {
        {  // in the TLS handshake
            ScriptedServer server;
            WebSocketClient client;
            WebSocketClientSettings settings = FakeTlsSettings();
            settings.handshakeTimeout = kNeverTimeout;
            ASSERT_TRUE(client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
            ASSERT_TRUE(server.AcceptConnection());
        }
        {  // in the opening request
            ScriptedServer server;
            WebSocketClient client;
            WebSocketClientSettings settings = FakeTlsSettings();
            settings.handshakeTimeout = kNeverTimeout;
            ASSERT_TRUE(client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
            ASSERT_TRUE(AcceptFakeTlsAndRequest(server));
        }
        {  // open, a read is blocked
            ScriptedServer server;
            Session session;
            WebSocketClientSettings settings = FakeTlsSettings();
            settings.closeTimeout = kNeverTimeout;
            ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
            ASSERT_TRUE(AcceptFakeTlsAndRequest(server));
            server.Accept();
            ASSERT_TRUE(session.WaitForOpened());
        }
        {  // closing: our close frame is sent and the server never answers
            ScriptedServer server;
            Session session;
            WebSocketClientSettings settings = FakeTlsSettings();
            settings.closeTimeout = kNeverTimeout;
            ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
            ASSERT_TRUE(AcceptFakeTlsAndRequest(server));
            server.Accept();
            ASSERT_TRUE(session.WaitForOpened());
            session.client.Close();
            ASSERT_TRUE(server.ReadFrame().has_value());
        }
        {  // ended
            ScriptedServer server;
            Session session;
            ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), FakeTlsSettings()).has_value());
            ASSERT_TRUE(AcceptFakeTlsAndRequest(server));
            server.Accept();
            ASSERT_TRUE(session.WaitForOpened());
            server.Drop();
            ASSERT_TRUE(session.WaitForClosed());
        }
    }

    TEST(WebSocketClientTest, AFactoryThatGivesNothingEndsWithAReason) {
        ScriptedServer server;
        Session session;
        WebSocketClientSettings settings = QuickSettings();
        settings.tls.factory = [] { return UniquePtr<ITlsStream>(); };
        ASSERT_TRUE(session.client.Open(server.TlsUrl().c_str(), std::move(settings)).has_value());
        ASSERT_NO_FATAL_FAILURE(session.ExpectSingleClosed());
        EXPECT_EQ(session.Closed().closeCode, WebSocketCloseCode::kAbnormalClosure);
    }

    TEST(WebSocketClientTest, PollingWithNothingToDoDoesNotAllocateOrBlock) {
        WebSocketClient client;
        WebSocketClientEvent event;
        event.text.reserve(64);
        const auto capacity = event.text.capacity();
        const AllocTracker::ThreadCounters before = AllocTracker::GetThreadCounters();
        for (int i = 0; i < 1000; ++i) {
            EXPECT_FALSE(client.PollEvent(event));
        }
        const AllocTracker::ThreadCounters after = AllocTracker::GetThreadCounters();
        EXPECT_EQ(event.text.capacity(), capacity);
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(after.count, before.count);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    TEST(WebSocketClientTest, ManyConnectionsInARowLeaveNothingBehind) {
        EchoServer server;
        for (int round = 0; round < 20; ++round) {
            Session session;
            ASSERT_TRUE(session.client.Open(server.Url().c_str()).has_value());
            ASSERT_TRUE(session.WaitForOpened());
            ASSERT_TRUE(session.client.SendText("x"));
            if (round % 3 == 0) {
                session.client.Close();
            } else if (round % 3 == 1) {
                session.client.Abort();
            }
            // round % 3 == 2: the destructor ends it
        }
        EXPECT_TRUE(WaitUntil({}, [&] { return server.Closed() == 20; }));
    }

}  // namespace BECore::Tests
