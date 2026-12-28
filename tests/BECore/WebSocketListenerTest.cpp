#include <BECore/WebSocketTestClient.h>
#include <Common/Printers.h>
#include <RemoteControl/WebSocketFrame.h>
#include <RemoteControl/WebSocketListener.h>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;

        constexpr std::chrono::milliseconds kShortWait{300};

        /// A frame of this size to a client that does not read keeps the writer busy, so that what is queued after it stays queued
        constexpr size_t kMoreThanTheSocketBuffersHold = 32 * 1024 * 1024;

        /// Everything the handler of the test saw, in the order it happened, safe to read from the test thread
        class Recorder {
        public:
            void Add(String event) {
                std::lock_guard<std::mutex> lock(_mutex);
                _events.push_back(std::move(event));
            }

            void AddConnection(const WebSocketHandler::ConnectionPtr& connection) {
                std::lock_guard<std::mutex> lock(_mutex);
                _connections.push_back(connection);
            }

            [[nodiscard]] Vector<String> Events() const {
                std::lock_guard<std::mutex> lock(_mutex);
                return _events;
            }

            [[nodiscard]] size_t CountPrefix(const String& prefix) const {
                std::lock_guard<std::mutex> lock(_mutex);
                size_t count = 0;
                for (const String& event : _events) {
                    count += StringView(event).starts_with(prefix) ? 1 : 0;
                }
                return count;
            }

            [[nodiscard]] WebSocketHandler::ConnectionPtr ConnectionAt(size_t index) const {
                std::lock_guard<std::mutex> lock(_mutex);
                return index < _connections.size() ? _connections[index] : WebSocketHandler::ConnectionPtr();
            }

            /// The open order of two clients is not the order they connected in: look a connection up by what it is
            [[nodiscard]] WebSocketHandler::ConnectionPtr ConnectionWithClientAddress(const char* address) const {
                std::lock_guard<std::mutex> lock(_mutex);
                for (const WebSocketHandler::ConnectionPtr& connection : _connections) {
                    if (connection && connection->GetClientAddress() == address) {
                        return connection;
                    }
                }
                return {};
            }

        private:
            mutable std::mutex _mutex;
            Vector<String> _events;
            Vector<WebSocketHandler::ConnectionPtr> _connections;
        };

        class WebSocketListenerTest : public ::testing::Test {
        protected:
            void TearDown() override {
                if (listener) {
                    listener->Stop();
                }
            }

            /// A listener whose handler records every call and answers a text with the same text; "quit" is refused (the connection ends)
            uint16_t Start(WebSocketListenerSettings settings = {}) {
                WebSocketHandler handler;
                handler.onOpen = [this](const WebSocketHandler::ConnectionPtr& connection) {
                    recorder.AddConnection(connection);
                    recorder.Add(Format("open:{}", connection->GetId()));
                };
                handler.onMessage = [this](const WebSocketHandler::ConnectionPtr& connection, WebSocketMessageView message) {
                    const String text(message.GetText().data(), message.GetText().size());
                    recorder.Add(Format("text:{}:{}", connection->GetId(), text));
                    if (text == "quit") {
                        return false;
                    }
                    connection->QueueText(message.GetText());
                    return true;
                };
                handler.onClosed = [this](const WebSocketHandler::ConnectionPtr& connection) { recorder.Add(Format("closed:{}", connection->GetId())); };

                listener = MakeUnique<WebSocketListener>(std::move(settings), std::move(handler));
                const auto port = listener->Start(0);
                EXPECT_TRUE(port.has_value()) << (port.has_value() ? "" : port.error().message.c_str());
                return port.value_or(0);
            }

            /// A client that finished the handshake
            Optional<WebSocketTestClient> Connect(uint16_t port, const String& extraHeaders = "") {
                auto client = WebSocketTestClient::Open(port);
                if (client && !client->Handshake(port, extraHeaders)) {
                    ADD_FAILURE() << "the handshake was not accepted";
                    return std::nullopt;
                }
                return client;
            }

            /// The answer to a handshake request of a new client ("" when none came)
            String TryHandshake(uint16_t port, const String& extraHeaders = "", const String& host = "") {
                auto client = WebSocketTestClient::Open(port);
                if (!client) {
                    return {};
                }
                client->Send(HandshakeRequest(port, extraHeaders, host));
                return client->ReadHttpResponse();
            }

            bool WaitForEvents(const String& prefix, size_t count) {
                return WaitUntil({}, [&] { return recorder.CountPrefix(prefix) >= count; });
            }

            Recorder recorder;
            UniquePtr<WebSocketListener> listener;
        };

    }  // namespace

    TEST_F(WebSocketListenerTest, StartReportsThePortAndStopIsHarmless) {
        WebSocketListener idle({}, {});
        idle.Stop();
        EXPECT_FALSE(idle.IsRunning());

        const uint16_t port = Start();
        EXPECT_NE(port, 0);
        EXPECT_TRUE(listener->IsRunning());
        EXPECT_EQ(listener->GetPort(), port);

        listener->Stop();
        listener->Stop();
        EXPECT_FALSE(listener->IsRunning());
        EXPECT_EQ(listener->GetPort(), 0);
    }

    TEST_F(WebSocketListenerTest, StartingTwiceOrOnATakenPortIsAnError) {
        const uint16_t port = Start();
        const auto again = listener->Start(0);
        ASSERT_FALSE(again.has_value());
        EXPECT_EQ(again.error().code, RemoteControlErrors::kAlreadyRunning);

        WebSocketListener other({}, {});
        const auto taken = other.Start(port);
        ASSERT_FALSE(taken.has_value());
        EXPECT_EQ(taken.error().code, RemoteControlErrors::kListenFailed);
        EXPECT_FALSE(other.IsRunning());
    }

    TEST_F(WebSocketListenerTest, HandlerSeesOpenTextsAndClosedInOrder) {
        const uint16_t port = Start();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        client->SendText("one");
        client->SendText("two");
        for (const char* expected : {"one", "two"}) {
            const auto frame = client->WaitForFrame();
            ASSERT_TRUE(frame.has_value());
            EXPECT_EQ(frame->opcode, WebSocketOpcode::kText);
            EXPECT_EQ(frame->payload, expected);
        }

        client->Send(AsBytes(EncodeCloseFrame(WebSocketCloseCode::kNormal, "bye", kClientMask)));
        ASSERT_TRUE(client->WaitForEndOfStream());
        ASSERT_TRUE(WaitForEvents("closed:", 1));
        EXPECT_EQ(recorder.Events(), (Vector<String>{"open:1", "text:1:one", "text:1:two", "closed:1"}));
    }

    TEST_F(WebSocketListenerTest, ClosedRunsOncePerConnectionHoweverItEnds) {
        const uint16_t port = Start();
        auto byCloseFrame = Connect(port);
        auto dropped = Connect(port);
        auto brokeProtocol = Connect(port);
        auto refused = Connect(port);
        auto leftToStop = Connect(port);
        ASSERT_TRUE(byCloseFrame && dropped && brokeProtocol && refused && leftToStop);
        ASSERT_TRUE(WaitForEvents("open:", 5));

        byCloseFrame->Send(AsBytes(EncodeCloseFrame(WebSocketCloseCode::kNormal, {}, kClientMask)));
        dropped->Drop();
        brokeProtocol->Send(AsBytes(EncodeTextFrame("unmasked")));
        refused->SendText("quit");

        ASSERT_TRUE(WaitForEvents("closed:", 4));
        const auto protocolFrame = brokeProtocol->WaitForFrame();
        ASSERT_TRUE(protocolFrame.has_value());
        EXPECT_EQ(CloseCodeOf(*protocolFrame), WebSocketCloseCode::kProtocolError);
        EXPECT_EQ(recorder.CountPrefix("closed:"), 4u);

        listener->Stop();
        EXPECT_EQ(recorder.CountPrefix("closed:"), 5u);
        std::this_thread::sleep_for(kShortWait);
        EXPECT_EQ(recorder.CountPrefix("closed:"), 5u) << "a callback ran after Stop() returned";

        Map<String, int> perConnection;
        for (const String& event : recorder.Events()) {
            if (StringView(event).starts_with("closed:")) {
                ++perConnection[event];
            }
        }
        EXPECT_EQ(perConnection.size(), 5u);
        for (const auto& [event, count] : perConnection) {
            EXPECT_EQ(count, 1) << event;
        }
    }

    TEST_F(WebSocketListenerTest, ConnectionThatNeverFinishedTheHandshakeIsNotReportedAtAll) {
        const uint16_t port = Start();
        auto silent = WebSocketTestClient::Open(port);
        auto halfway = WebSocketTestClient::Open(port);
        ASSERT_TRUE(silent && halfway);
        halfway->Send(String("GET / HTT"));
        // Connections are accepted in order: the refusal of a later one, which the handler never hears of, proves these two were taken
        EXPECT_TRUE(StringView(TryHandshake(port, "", "evil.example")).starts_with("HTTP/1.1 403 "));

        listener->Stop();
        EXPECT_TRUE(silent->WaitForEndOfStream());
        EXPECT_TRUE(halfway->WaitForEndOfStream());
        EXPECT_TRUE(recorder.Events().empty());
    }

    TEST_F(WebSocketListenerTest, ClientThatDripsItsRequestIsCutAtTheHandshakeDeadline) {
        WebSocketListenerSettings settings;
        settings.handshakeTimeout = 600ms;
        const uint16_t port = Start(settings);
        auto dripper = WebSocketTestClient::Open(port);
        ASSERT_TRUE(dripper.has_value());

        // One byte now and then, each well inside the timeout, and never the blank line that ends the head: the timeout counts from
        // the connect, not from the last byte, so the server has to hang up although the client never goes quiet for long
        constexpr std::chrono::milliseconds kDripInterval{50};
        dripper->Send(String("GET / HTTP/1.1\r\nX-Slow: "));
        const bool hungUp = WaitUntil([&] {
            std::this_thread::sleep_for(kDripInterval);
            return !dripper->TrySend(AsBytes(String("a")));
        });
        EXPECT_TRUE(hungUp) << "a client that sends a byte every " << kDripInterval.count() << " ms held its slot past the handshake timeout";
        EXPECT_TRUE(dripper->WaitForEndOfStream());
        EXPECT_TRUE(recorder.Events().empty()) << "the handler must never hear of it";
    }

    TEST_F(WebSocketListenerTest, HandlerThatRefusesAMessageEndsTheConnection) {
        const uint16_t port = Start();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        client->SendText("quit");
        EXPECT_TRUE(client->WaitForEndOfStream());
        EXPECT_TRUE(WaitForEvents("closed:", 1));
    }

    TEST_F(WebSocketListenerTest, PerAddressLimitRefusesTheNextClientAndFreesTheSlot) {
        WebSocketListenerSettings settings;
        settings.maxConnectionsPerAddress = 2;
        settings.busyMessage = "too many from you";
        const uint16_t port = Start(settings);

        auto first = Connect(port);
        auto second = Connect(port);
        ASSERT_TRUE(first && second);

        const String refused = TryHandshake(port);
        EXPECT_TRUE(StringView(refused).starts_with("HTTP/1.1 503 Service Unavailable\r\n")) << refused;
        EXPECT_NE(refused.find("too many from you"), String::npos);

        // The two are not affected, and when one leaves the slot is free again
        second->Send(AsBytes(EncodeCloseFrame(WebSocketCloseCode::kNormal, {}, kClientMask)));
        ASSERT_TRUE(second->WaitForEndOfStream());
        EXPECT_TRUE(WaitForHandshakeAccepted(port));
        first->SendText("still here");
        EXPECT_TRUE(first->WaitForFrame().has_value());
    }

    TEST_F(WebSocketListenerTest, PerAddressLimitOfZeroIsOff) {
        const uint16_t port = Start();
        Vector<WebSocketTestClient> clients;
        for (int i = 0; i < 10; ++i) {
            auto client = Connect(port);
            ASSERT_TRUE(client.has_value()) << i;
            clients.push_back(std::move(*client));
        }
    }

    TEST_F(WebSocketListenerTest, MaxConnectionsRefusesTheNextClient) {
        WebSocketListenerSettings settings;
        settings.maxConnections = 2;
        const uint16_t port = Start(settings);

        auto first = Connect(port);
        auto second = Connect(port);
        ASSERT_TRUE(first && second);
        const String refused = TryHandshake(port);
        EXPECT_TRUE(StringView(refused).starts_with("HTTP/1.1 503 Service Unavailable\r\n")) << refused;
        EXPECT_EQ(refused.find("control"), String::npos) << "the default text names no product";
    }

    TEST_F(WebSocketListenerTest, MessageOverTheLimitClosesWithTooBigAndOneAtTheLimitPasses) {
        WebSocketListenerSettings settings;
        settings.maxMessageBytes = 64;
        const uint16_t port = Start(settings);
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        client->SendText(String(64, 'x'));
        const auto echoed = client->WaitForFrame();
        ASSERT_TRUE(echoed.has_value());
        EXPECT_EQ(echoed->payload.size(), 64u);

        // Only the header of a frame that announces more than the limit: the server must not wait for the payload
        Vector<uint8_t> header = {0x81, 0xFE, 0x00, 65};
        header.insert(header.end(), kClientMask.data(), kClientMask.data() + kClientMask.size());
        client->Send(AsBytes(header));
        const auto frame = client->WaitForFrame();
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->opcode, WebSocketOpcode::kClose);
        EXPECT_EQ(CloseCodeOf(*frame), WebSocketCloseCode::kMessageTooBig);
        EXPECT_TRUE(client->WaitForEndOfStream());
    }

    TEST(WebSocketListenerSettingsTest, MessageLimitDefaultsToTheTransportDefault) {
        EXPECT_EQ(WebSocketListenerSettings{}.maxMessageBytes, kWebSocketDefaultMaxMessageBytes);
    }

    TEST_F(WebSocketListenerTest, PingIsAnsweredByTheListenerAndBinaryIsRefused) {
        const uint16_t port = Start();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        const String payload = "are you there";
        client->Send(AsBytes(EncodeFrame(WebSocketOpcode::kPing, AsBytes(payload), kClientMask)));
        const auto pong = client->WaitForFrame();
        ASSERT_TRUE(pong.has_value());
        EXPECT_EQ(pong->opcode, WebSocketOpcode::kPong);
        EXPECT_EQ(pong->payload, payload);

        client->Send(AsBytes(EncodeFrame(WebSocketOpcode::kBinary, AsBytes(String("\x01")), kClientMask)));
        const auto close = client->WaitForFrame();
        ASSERT_TRUE(close.has_value());
        EXPECT_EQ(CloseCodeOf(*close), WebSocketCloseCode::kUnsupportedData);
        EXPECT_EQ(recorder.CountPrefix("text:"), 0u);
    }

    TEST_F(WebSocketListenerTest, PublicPolicyChecksTheOriginAndNotTheHost) {
        WebSocketListenerSettings settings;
        settings.bind = SocketBind::AnyAddress;
        settings.policy.loopbackOnly = false;
        settings.policy.allowedOrigins = {"https://good.example"};
        const uint16_t port = Start(settings);

        EXPECT_TRUE(StringView(TryHandshake(port, "Origin: https://good.example\r\n", "game.example.net")).starts_with("HTTP/1.1 101 "));
        EXPECT_TRUE(StringView(TryHandshake(port, "Origin: https://evil.example\r\n", "game.example.net")).starts_with("HTTP/1.1 403 Forbidden\r\n"));
        EXPECT_TRUE(StringView(TryHandshake(port, "", "game.example.net")).starts_with("HTTP/1.1 101 ")) << "a program sends no Origin";
    }

    TEST_F(WebSocketListenerTest, LoopbackPolicyStillRefusesAForeignHost) {
        const uint16_t port = Start();
        EXPECT_TRUE(StringView(TryHandshake(port, "", "game.example.net")).starts_with("HTTP/1.1 403 Forbidden\r\n"));
    }

    TEST_F(WebSocketListenerTest, PublicListenerAnswersTheHealthCheckAndFreesTheSlot) {
        WebSocketListenerSettings settings;
        settings.bind = SocketBind::AnyAddress;
        settings.policy.loopbackOnly = false;
        settings.policy.healthPath = "/healthz";
        settings.maxConnectionsPerAddress = 1;
        const uint16_t port = Start(settings);

        for (int probe = 0; probe < 3; ++probe) {
            String response;
            bool ended = false;
            // The slot of the probe before is free a moment after its stream ended (WaitForHandshakeAccepted): one that comes earlier is refused as busy
            ASSERT_TRUE(WaitUntil([&] {
                auto client = WebSocketTestClient::Open(port);
                if (!client) {
                    return true;
                }
                client->Send(String("GET /healthz HTTP/1.1\r\nHost: game.example.net\r\n\r\n"));
                response = client->ReadHttpResponse();
                ended = client->WaitForEndOfStream();
                return !StringView(response).starts_with("HTTP/1.1 503 ");
            })) << "the slot was never freed";
            EXPECT_TRUE(StringView(response).starts_with("HTTP/1.1 200 OK\r\n")) << response;
            EXPECT_TRUE(StringView(response).ends_with("\r\n\r\nok")) << response;
            EXPECT_TRUE(ended);
        }
        EXPECT_TRUE(recorder.Events().empty()) << "the handler must never hear of a health check";

        // Each probe freed its slot (one connection per address is allowed): a client can still connect
        EXPECT_TRUE(WaitForHandshakeAccepted(port, "", "game.example.net"));
    }

    TEST_F(WebSocketListenerTest, OtherRequestsOfAPublicListenerWithAHealthPathAreJudgedAsBefore) {
        WebSocketListenerSettings settings;
        settings.bind = SocketBind::AnyAddress;
        settings.policy.loopbackOnly = false;
        settings.policy.healthPath = "/healthz";
        const uint16_t port = Start(settings);

        auto other = WebSocketTestClient::Open(port);
        ASSERT_TRUE(other.has_value());
        other->Send(String("GET /other HTTP/1.1\r\nHost: game.example.net\r\n\r\n"));
        const String refused = other->ReadHttpResponse();
        EXPECT_TRUE(StringView(refused).starts_with("HTTP/1.1 400 Bad Request\r\n")) << refused;
        EXPECT_NE(refused.find("expected 'Upgrade: websocket'"), String::npos);

        EXPECT_TRUE(StringView(TryHandshake(port, "", "game.example.net")).starts_with("HTTP/1.1 101 ")) << "a handshake on any path still opens";
    }

    TEST_F(WebSocketListenerTest, LoopbackListenerDoesNotAnswerTheHealthCheck) {
        WebSocketListenerSettings settings;
        settings.policy.healthPath = "/healthz";  // ignored while loopbackOnly is true
        const uint16_t port = Start(settings);

        auto client = WebSocketTestClient::Open(port);
        ASSERT_TRUE(client.has_value());
        client->Send(String("GET /healthz HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"));
        const String response = client->ReadHttpResponse();
        EXPECT_TRUE(StringView(response).starts_with("HTTP/1.1 400 Bad Request\r\n")) << response;
    }

    TEST_F(WebSocketListenerTest, ForEachOpenConnectionVisitsOnlyConnectionsWithADoneHandshake) {
        const uint16_t port = Start();
        auto first = Connect(port);
        auto second = Connect(port);
        auto unfinished = WebSocketTestClient::Open(port);
        ASSERT_TRUE(first && second && unfinished);
        unfinished->Send(String("GET / HTT"));
        ASSERT_TRUE(WaitForEvents("open:", 2));

        int visited = 0;
        listener->ForEachOpenConnection([&visited](WebSocketConnection& connection) {
            ++visited;
            connection.QueueText("broadcast");
        });
        EXPECT_EQ(visited, 2);
        for (WebSocketTestClient* client : {&*first, &*second}) {
            const auto frame = client->WaitForFrame();
            ASSERT_TRUE(frame.has_value());
            EXPECT_EQ(frame->payload, "broadcast");
        }

        // A connection that ended is not visited
        first->Send(AsBytes(EncodeCloseFrame(WebSocketCloseCode::kNormal, {}, kClientMask)));
        ASSERT_TRUE(first->WaitForEndOfStream());
        visited = 0;
        listener->ForEachOpenConnection([&visited](WebSocketConnection&) { ++visited; });
        EXPECT_EQ(visited, 1);
    }

    TEST_F(WebSocketListenerTest, ForEachOpenConnectionReachesMoreConnectionsThanItCopiesInline) {
        const uint16_t port = Start();
        constexpr size_t kClients = WebSocketListener::kVisitInline + 4;
        Vector<WebSocketTestClient> clients;
        for (size_t index = 0; index < kClients; ++index) {
            auto client = Connect(port);
            ASSERT_TRUE(client.has_value());
            clients.push_back(std::move(*client));
        }
        ASSERT_TRUE(WaitForEvents("open:", kClients));

        size_t visited = 0;
        listener->ForEachOpenConnection([&visited](WebSocketConnection& connection) {
            ++visited;
            connection.QueueText("all");
        });
        EXPECT_EQ(visited, kClients);
        for (WebSocketTestClient& client : clients) {
            const auto frame = client.WaitForFrame();
            ASSERT_TRUE(frame.has_value());
            EXPECT_EQ(frame->payload, "all");
        }
    }

    TEST_F(WebSocketListenerTest, AClientThatDoesNotTakeItsCloseFrameIsCutAfterTheCloseTimeout) {
        WebSocketListenerSettings settings;
        settings.closeTimeout = 200ms;
        settings.maxOutboxBytes = 2 * kMoreThanTheSocketBuffersHold;
        const uint16_t port = Start(settings);
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());
        ASSERT_TRUE(WaitUntil({}, [&] { return recorder.CountPrefix("open:") == 1; }));

        const WebSocketHandler::ConnectionPtr connection = recorder.ConnectionAt(0);
        ASSERT_TRUE(connection->QueueText(String(kMoreThanTheSocketBuffersHold, 'x')));
        ASSERT_TRUE(connection->QueueClose(WebSocketCloseCode::kNormal, "bye"));

        EXPECT_TRUE(WaitUntil({}, [&] { return recorder.CountPrefix("closed:") == 1; })) << "the connection keeps its threads and its slot";
    }

    TEST_F(WebSocketListenerTest, AFloodOfPingsFromAClientThatDoesNotReadKeepsOnePongWithTheLatestPayload) {
        constexpr int kPings = 10'000;
        WebSocketListenerSettings settings;
        // Room for the big frame and a few small ones: a pong of its own per ping would pass it
        settings.maxOutboxBytes = kMoreThanTheSocketBuffersHold + 64 * 1024;
        const uint16_t port = Start(settings);
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());
        ASSERT_TRUE(WaitForEvents("open:", 1));
        const WebSocketHandler::ConnectionPtr connection = recorder.ConnectionAt(0);
        ASSERT_TRUE(connection->QueueText(String(kMoreThanTheSocketBuffersHold, 'x')));

        const Vector<uint8_t> ping = EncodeFrame(WebSocketOpcode::kPing, {}, kClientMask);
        Vector<uint8_t> flood;
        for (int i = 0; i < kPings; ++i) {
            flood.insert(flood.end(), ping.begin(), ping.end());
        }
        client->Send(AsBytes(flood));
        client->Send(AsBytes(EncodeFrame(WebSocketOpcode::kPing, AsBytes(String("latest")), kClientMask)));
        client->SendText("done");
        ASSERT_TRUE(WaitForEvents("text:1:done", 1));
        EXPECT_TRUE(connection->IsOpen());

        const auto big = client->WaitForFrame();
        ASSERT_TRUE(big.has_value());
        EXPECT_EQ(big->payload.size(), kMoreThanTheSocketBuffersHold);
        const auto pong = client->WaitForFrame();
        ASSERT_TRUE(pong.has_value());
        EXPECT_EQ(pong->opcode, WebSocketOpcode::kPong);
        EXPECT_EQ(pong->payload, "latest");
        const auto echo = client->WaitForFrame();
        ASSERT_TRUE(echo.has_value());
        EXPECT_EQ(echo->payload, "done") << "more than one pong waited";

        client->Send(AsBytes(EncodeFrame(WebSocketOpcode::kPing, AsBytes(String("again")), kClientMask)));
        const auto next = client->WaitForFrame();
        ASSERT_TRUE(next.has_value());
        EXPECT_EQ(next->opcode, WebSocketOpcode::kPong);
        EXPECT_EQ(next->payload, "again");
    }

    TEST_F(WebSocketListenerTest, TinyMessagesToAClientThatDoesNotReadHitTheCapByTheirCount) {
        WebSocketListenerSettings settings;
        settings.maxOutboxBytes = kMoreThanTheSocketBuffersHold + 1024 * 1024;
        const uint16_t port = Start(settings);
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());
        ASSERT_TRUE(WaitForEvents("open:", 1));
        const WebSocketHandler::ConnectionPtr connection = recorder.ConnectionAt(0);
        ASSERT_TRUE(connection->QueueText(String(kMoreThanTheSocketBuffersHold, 'x')));

        // Their bytes alone would let many times more in
        const size_t mostThatFit = settings.maxOutboxBytes / WebSocketConnection::kQueuedFrameCostBytes;
        size_t accepted = 0;
        while (accepted <= mostThatFit && connection->QueueText("x")) {
            ++accepted;
        }
        EXPECT_LE(accepted, mostThatFit);
        EXPECT_TRUE(WaitForEvents("closed:", 1));
    }

    TEST_F(WebSocketListenerTest, ASentFrameNoLongerCountsAgainstTheCap) {
        constexpr int kRounds = 16;
        WebSocketListenerSettings settings;
        settings.maxOutboxBytes = 4 * WebSocketConnection::kQueuedFrameCostBytes;
        const uint16_t port = Start(settings);
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());
        for (int i = 0; i < kRounds; ++i) {
            client->SendText("hello");
            const auto echo = client->WaitForFrame();
            ASSERT_TRUE(echo.has_value()) << "round " << i;
            EXPECT_EQ(echo->payload, "hello");
        }
    }

    TEST_F(WebSocketListenerTest, AFrameOverTheCapByItselfIsRefusedAndTheClientStays) {
        constexpr size_t kLargest = 1000;
        WebSocketListenerSettings settings;
        settings.maxOutboxBytes = GetWebSocketFrameSize(kLargest) + WebSocketConnection::kQueuedFrameCostBytes;
        const uint16_t port = Start(settings);
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());
        ASSERT_TRUE(WaitForEvents("open:", 1));
        const WebSocketHandler::ConnectionPtr connection = recorder.ConnectionAt(0);

        const String over(kLargest + 1, 'x');
        EXPECT_FALSE(connection->FitsSendQueue(over.size()));
        EXPECT_FALSE(connection->QueueText(over));
        EXPECT_FALSE(connection->QueueShared(WebSocketSharedFrame::MakeText(over)));
        EXPECT_TRUE(connection->IsOpen());

        EXPECT_TRUE(connection->FitsSendQueue(kLargest));
        EXPECT_TRUE(connection->QueueText(String(kLargest, 'y')));
        const auto received = client->WaitForFrame();
        ASSERT_TRUE(received.has_value());
        EXPECT_EQ(received->payload, String(kLargest, 'y'));
    }

    TEST_F(WebSocketListenerTest, ARefusedClientThatSaysNothingStillGetsItsAnswer) {
        WebSocketListenerSettings settings;
        settings.maxConnections = 1;
        const uint16_t port = Start(settings);
        auto occupant = Connect(port);
        ASSERT_TRUE(occupant.has_value());

        auto silent = WebSocketTestClient::Open(port);
        ASSERT_TRUE(silent.has_value());

        const String refused = silent->ReadHttpResponse();
        EXPECT_TRUE(StringView(refused).starts_with("HTTP/1.1 503 ")) << refused;
    }

    TEST_F(WebSocketListenerTest, AHeadOverTheLimitIsAnsweredWholeAlthoughMoreFollowsIt) {
        const uint16_t port = Start();
        auto client = WebSocketTestClient::Open(port);
        ASSERT_TRUE(client.has_value());

        // Far more than the server reads of a head, so most of it is unread when the answer goes out
        client->Send(String(kMaxHandshakeBytes * 16, 'a'));
        const String refused = client->ReadHttpResponse();
        EXPECT_TRUE(StringView(refused).starts_with("HTTP/1.1 431 ")) << refused;
        EXPECT_TRUE(StringView(refused).ends_with("too long")) << refused;
        EXPECT_TRUE(client->WaitForEndOfStream());
    }

    TEST_F(WebSocketListenerTest, AFloodOfRefusedClientsLeavesTheServerWorking) {
        constexpr int kMoreThanTheRefusalsQueued = 64;
        WebSocketListenerSettings settings;
        settings.maxConnections = 1;
        const uint16_t port = Start(settings);
        auto occupant = Connect(port);
        ASSERT_TRUE(occupant.has_value());

        Vector<WebSocketTestClient> refused;
        for (int i = 0; i < kMoreThanTheRefusalsQueued; ++i) {
            auto client = WebSocketTestClient::Open(port);
            ASSERT_TRUE(client.has_value());
            refused.push_back(std::move(*client));
        }
        occupant->Drop();

        EXPECT_TRUE(WaitForHandshakeAccepted(port)) << "the free slot was never given out";
    }

    TEST_F(WebSocketListenerTest, StopEndsOpenAndUnfinishedConnectionsPromptly) {
        WebSocketListenerSettings settings;
        settings.handshakeTimeout = std::chrono::minutes(2);  // longer than any stall of a loaded machine
        const uint16_t port = Start(settings);
        auto silent = WebSocketTestClient::Open(port);
        auto halfway = WebSocketTestClient::Open(port);
        ASSERT_TRUE(silent && halfway);
        halfway->Send(String("GET / HTT"));
        // Accepted after the two above: its handshake proves they were taken
        auto open = Connect(port);
        ASSERT_TRUE(open.has_value());

        const auto before = std::chrono::steady_clock::now();
        listener->Stop();
        EXPECT_LT(std::chrono::steady_clock::now() - before, settings.handshakeTimeout) << "Stop() waited for the handshake timeout";
        EXPECT_TRUE(open->WaitForEndOfStream());
        EXPECT_TRUE(silent->WaitForEndOfStream());
        EXPECT_TRUE(halfway->WaitForEndOfStream());
        EXPECT_EQ(recorder.CountPrefix("closed:"), 1u);
    }

    TEST_F(WebSocketListenerTest, IdsAreUniqueIncreasingAndNotReusedAfterARestart) {
        const uint16_t port = Start();
        for (int i = 0; i < 3; ++i) {
            auto client = Connect(port);
            ASSERT_TRUE(client.has_value());
            ASSERT_TRUE(WaitForEvents("open:", static_cast<size_t>(i) + 1));
        }
        listener->Stop();
        const auto again = listener->Start(0);
        ASSERT_TRUE(again.has_value());
        auto client = Connect(*again);
        ASSERT_TRUE(client.has_value());
        ASSERT_TRUE(WaitForEvents("open:", 4));

        Vector<uint64_t> ids;
        for (const String& event : recorder.Events()) {
            if (StringView(event).starts_with("open:")) {
                ids.push_back(StringUtils::ParseNumber<uint64_t>(StringView(event).substr(5)).value_or(0));
            }
        }
        ASSERT_EQ(ids.size(), 4u);
        for (size_t i = 1; i < ids.size(); ++i) {
            EXPECT_GT(ids[i], ids[i - 1]);
        }
    }

    TEST_F(WebSocketListenerTest, ByteCounterGrowsWithEveryReceive) {
        const uint16_t port = Start();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());
        ASSERT_TRUE(WaitForEvents("open:", 1));
        const auto connection = recorder.ConnectionAt(0);
        ASSERT_NE(connection, nullptr);

        const uint64_t afterHandshake = connection->GetBytesReceived();
        EXPECT_GE(afterHandshake, HandshakeRequest(port).size());

        const auto frame = EncodeTextFrame("count me", kClientMask);
        client->Send(AsBytes(frame));
        ASSERT_TRUE(WaitUntil({}, [&] { return connection->GetBytesReceived() == afterHandshake + frame.size(); }));
    }

    TEST_F(WebSocketListenerTest, PeerAddressIsTheClientsAddress) {
        const uint16_t port = Start();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());
        ASSERT_TRUE(WaitForEvents("open:", 1));
        EXPECT_EQ(recorder.ConnectionAt(0)->GetPeerAddress(), "127.0.0.1");
    }

    TEST_F(WebSocketListenerTest, ClientAddressIsThePeerAddressWithoutTrustedProxies) {
        const uint16_t port = Start();
        auto client = Connect(port, "X-Forwarded-For: 203.0.113.9\r\n");
        ASSERT_TRUE(client.has_value());
        ASSERT_TRUE(WaitForEvents("open:", 1));
        EXPECT_EQ(recorder.ConnectionAt(0)->GetClientAddress(), "127.0.0.1") << "hops 0 never reads the header";
    }

    TEST_F(WebSocketListenerTest, TrustedProxyHopsAdmitsDifferentForwardedAddressesUnderALimitOfOne) {
        WebSocketListenerSettings settings;
        settings.maxConnectionsPerAddress = 1;
        settings.policy.trustedProxyHops = 1;
        settings.busyMessage = "too many from you";
        const uint16_t port = Start(settings);

        auto first = Connect(port, "X-Forwarded-For: 203.0.113.1\r\n");
        auto second = Connect(port, "X-Forwarded-For: 203.0.113.2\r\n");
        ASSERT_TRUE(first && second) << "the socket address is the proxy's: it is not what the limit counts";
        ASSERT_TRUE(WaitForEvents("open:", 2));
        const WebSocketHandler::ConnectionPtr firstOpened = recorder.ConnectionWithClientAddress("203.0.113.1");
        ASSERT_NE(firstOpened, nullptr);
        EXPECT_EQ(firstOpened->GetPeerAddress(), "127.0.0.1");
        EXPECT_NE(recorder.ConnectionWithClientAddress("203.0.113.2"), nullptr);

        // The same forwarded address again is refused after its handshake, before the handler hears of it
        const String refused = TryHandshake(port, "X-Forwarded-For: 203.0.113.1\r\n");
        EXPECT_TRUE(StringView(refused).starts_with("HTTP/1.1 503 Service Unavailable\r\n")) << refused;
        EXPECT_NE(refused.find("too many from you"), String::npos);
        EXPECT_EQ(recorder.CountPrefix("open:"), 2u);

        // A forged left entry changes nothing: the rightmost one is the client
        const String forged = TryHandshake(port, "X-Forwarded-For: 203.0.113.2, 203.0.113.1\r\n");
        EXPECT_TRUE(StringView(forged).starts_with("HTTP/1.1 503 ")) << forged;

        // The slot of a client that leaves is free again
        first->Send(AsBytes(EncodeCloseFrame(WebSocketCloseCode::kNormal, {}, kClientMask)));
        ASSERT_TRUE(first->WaitForEndOfStream());
        EXPECT_TRUE(WaitForHandshakeAccepted(port, "X-Forwarded-For: 203.0.113.1\r\n"));
    }

    TEST_F(WebSocketListenerTest, TrustedProxyHopsFallsBackToThePeerAddressWithoutAUsableEntry) {
        WebSocketListenerSettings settings;
        settings.maxConnectionsPerAddress = 1;
        settings.policy.trustedProxyHops = 2;
        const uint16_t port = Start(settings);

        auto first = Connect(port, "X-Forwarded-For: 203.0.113.9\r\n");  // one entry for two hops
        ASSERT_TRUE(first.has_value());
        ASSERT_TRUE(WaitForEvents("open:", 1));
        EXPECT_EQ(recorder.ConnectionAt(0)->GetClientAddress(), "127.0.0.1");
        EXPECT_TRUE(StringView(TryHandshake(port, "X-Forwarded-For: not an address, 203.0.113.9\r\n")).starts_with("HTTP/1.1 503 ")) << "the peer address is now in use";
        EXPECT_TRUE(StringView(TryHandshake(port)).starts_with("HTTP/1.1 503 "));
        EXPECT_TRUE(StringView(TryHandshake(port, "X-Forwarded-For: 203.0.113.5, 203.0.113.9\r\n")).starts_with("HTTP/1.1 101 ")) << "a client with two entries is the first of them";
    }

    TEST_F(WebSocketListenerTest, TrustedProxyHopsWithoutALimitStillTellsTheClientAddress) {
        WebSocketListenerSettings settings;
        settings.policy.trustedProxyHops = 1;
        const uint16_t port = Start(settings);
        auto first = Connect(port, "X-Forwarded-For: 203.0.113.1\r\n");
        auto second = Connect(port, "X-Forwarded-For: 203.0.113.1\r\n");
        ASSERT_TRUE(first && second);
        ASSERT_TRUE(WaitForEvents("open:", 2));
        EXPECT_EQ(recorder.ConnectionAt(1)->GetClientAddress(), "203.0.113.1");
    }

    TEST_F(WebSocketListenerTest, ForwardedHeaderDoesNotSidestepThePerAddressLimitWithoutTrustedProxies) {
        WebSocketListenerSettings settings;
        settings.maxConnectionsPerAddress = 1;
        const uint16_t port = Start(settings);
        auto first = Connect(port, "X-Forwarded-For: 203.0.113.1\r\n");
        ASSERT_TRUE(first.has_value());
        const String refused = TryHandshake(port, "X-Forwarded-For: 203.0.113.2\r\n");
        EXPECT_TRUE(StringView(refused).starts_with("HTTP/1.1 503 ")) << refused;
    }

    TEST_F(WebSocketListenerTest, ASharedFrameReachesEveryConnectionAndOutlivesThem) {
        const uint16_t port = Start();
        Optional<WebSocketTestClient> clients[3] = {Connect(port), Connect(port), Connect(port)};
        ASSERT_TRUE(clients[0] && clients[1] && clients[2]);
        ASSERT_TRUE(WaitForEvents("open:", 3));

        IntrusivePtr<WebSocketSharedFrame> frame = WebSocketSharedFrame::MakeText("to everyone");
        for (size_t i = 0; i < 3; ++i) {
            ASSERT_TRUE(recorder.ConnectionAt(i)->QueueShared(frame));
        }
        for (Optional<WebSocketTestClient>& client : clients) {
            const auto received = client->WaitForFrame();
            ASSERT_TRUE(received.has_value());
            EXPECT_EQ(received->payload, "to everyone");
        }

        // A closing connection takes nothing after its close frame, shared frames included
        const WebSocketHandler::ConnectionPtr first = recorder.ConnectionAt(0);
        ASSERT_TRUE(first->QueueClose(WebSocketCloseCode::kNormal, {}));
        EXPECT_FALSE(first->QueueShared(frame));

        for (Optional<WebSocketTestClient>& client : clients) {
            client->Send(AsBytes(EncodeCloseFrame(WebSocketCloseCode::kNormal, {}, kClientMask)));
            EXPECT_TRUE(client->WaitForEndOfStream());
        }
        EXPECT_TRUE(WaitForEvents("closed:", 3));
        EXPECT_TRUE(WaitUntil({}, [&] { return frame.GetRefCount() == 1; })) << "a finished connection keeps its reference";
    }

    TEST_F(WebSocketListenerTest, ASharedFrameOverTheCapDropsOnlyTheConnectionThatDoesNotRead) {
        constexpr size_t kFrameBytes = 2 * 1024 * 1024;
        constexpr size_t kMostFramesToTry = 64;
        WebSocketListenerSettings settings;
        settings.maxOutboxBytes = 2 * kFrameBytes;
        const uint16_t port = Start(settings);
        // One at a time, so that connection k of the recorder is client k
        auto stuck = Connect(port);
        ASSERT_TRUE(stuck.has_value());
        ASSERT_TRUE(WaitForEvents("open:", 1));
        auto readerA = Connect(port);
        ASSERT_TRUE(readerA.has_value());
        ASSERT_TRUE(WaitForEvents("open:", 2));
        auto readerB = Connect(port);
        ASSERT_TRUE(readerB.has_value());
        ASSERT_TRUE(WaitForEvents("open:", 3));
        const WebSocketHandler::ConnectionPtr stuckConnection = recorder.ConnectionAt(0);
        const WebSocketHandler::ConnectionPtr connectionA = recorder.ConnectionAt(1);
        const WebSocketHandler::ConnectionPtr connectionB = recorder.ConnectionAt(2);

        const IntrusivePtr<WebSocketSharedFrame> frame = WebSocketSharedFrame::MakeText(String(kFrameBytes, 'x'));
        bool stuckWasDropped = false;
        for (size_t round = 0; round < kMostFramesToTry && !stuckWasDropped; ++round) {
            EXPECT_TRUE(connectionA->QueueShared(frame));
            EXPECT_TRUE(connectionB->QueueShared(frame));
            stuckWasDropped = !stuckConnection->QueueShared(frame);
            for (Optional<WebSocketTestClient>* reader : {&readerA, &readerB}) {
                const auto received = (*reader)->WaitForFrame();
                ASSERT_TRUE(received.has_value());
                EXPECT_EQ(received->payload.size(), kFrameBytes);
            }
        }
        EXPECT_TRUE(stuckWasDropped) << "a client that never reads must hit the cap";
        EXPECT_TRUE(WaitForEvents("closed:", 1));
        EXPECT_FALSE(stuckConnection->IsOpen());
        EXPECT_TRUE(connectionA->IsOpen());
        EXPECT_TRUE(connectionB->IsOpen());
    }

    TEST_F(WebSocketListenerTest, BroadcastTextReachesOpenConnectionsOnlyAndIsHarmlessWithoutAny) {
        const uint16_t port = Start();
        listener->BroadcastText("nobody listens");

        auto first = Connect(port);
        auto second = Connect(port);
        auto unfinished = WebSocketTestClient::Open(port);
        ASSERT_TRUE(first && second && unfinished);
        unfinished->Send(String("GET / HTT"));
        ASSERT_TRUE(WaitForEvents("open:", 2));

        listener->BroadcastText("hello all");
        for (WebSocketTestClient* client : {&*first, &*second}) {
            const auto frame = client->WaitForFrame();
            ASSERT_TRUE(frame.has_value());
            EXPECT_EQ(frame->payload, "hello all");
        }
        EXPECT_FALSE(unfinished->TryReadFrame().has_value()) << "a connection in its handshake gets no frame";
    }

    TEST_F(WebSocketListenerTest, AHandlerThatOwnsAMoveOnlyCaptureRunsForAConnectionAndIsDestroyedOnceWithTheListener) {
        struct Sentinel {
            explicit Sentinel(std::atomic<int>& target) : destroyed(target) {}
            ~Sentinel() {
                destroyed.fetch_add(1);
            }
            std::atomic<int>& destroyed;
            std::atomic<int> messages{0};
        };
        std::atomic<int> destroyed{0};
        {
            WebSocketHandler handler;
            handler.onMessage = [owned = MakeUnique<Sentinel>(destroyed)](const WebSocketHandler::ConnectionPtr& connection, WebSocketMessageView message) {
                owned->messages.fetch_add(1);
                connection->QueueText(message.GetText());
                return true;
            };
            listener = MakeUnique<WebSocketListener>(WebSocketListenerSettings{}, std::move(handler));
        }
        const auto started = listener->Start(0);
        ASSERT_TRUE(started.has_value());
        auto client = Connect(*started);
        ASSERT_TRUE(client.has_value());
        client->SendText("owned");
        const auto frame = client->WaitForFrame();
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->payload, "owned");
        EXPECT_EQ(destroyed.load(), 0) << "the handler is alive while the listener is";

        listener.reset();
        EXPECT_EQ(destroyed.load(), 1);
    }

}  // namespace BECore::Tests
