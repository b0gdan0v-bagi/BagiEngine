#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/WebSocketTestClient.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <RemoteControl/WebSocketFrame.h>
#include <RemoteControl/WebSocketHandshake.h>
#include <RemoteControl/WebSocketServer.h>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;

        /// The test thread plays the main thread: it drains the queue while it waits, so responses can come back
        template <typename Predicate>
        bool WaitUntil(ControlService& service, Predicate done, std::chrono::milliseconds limit = kClientWaitLimit) {
            return WaitUntil(WaitPump([&service] { service.Drain(); }), std::move(done), limit);
        }

        using TestClient = WebSocketTestClient;
        constexpr WebSocketMask kMask = kClientMask;

        void WriteEmptyObject(JsonWriter& writer) {
            writer.BeginObject();
            writer.EndObject();
        }

        String Request(int64_t id, StringView method, StringView paramsJson = "{}") {
            return Format("{{\"id\":{},\"method\":\"{}\",\"params\":{}}}", id, method, paramsJson);
        }

        /// The members of a response, read through the checked helpers
        struct Response {
            bool ok = false;
            int64_t id = -1;
            String errorCode;
            ControlReply reply;
        };

        Response ParseResponse(const String& text) {
            Response response;
            response.reply = ControlReply(StringView(text.c_str(), text.size()));
            if (!response.reply.View().IsObject()) {
                ADD_FAILURE() << "the response is not JSON: " << text;
                return response;
            }
            response.ok = response.reply.IsOk();
            response.id = IntOf(response.reply.View(), "id").value_or(-1);
            response.errorCode = response.reply.ErrorCode();
            return response;
        }

        class WebSocketServerTest : public ::testing::Test {
        protected:
            void SetUp() override {
                service.RegisterHandler("ping", [](ControlCall& call) {
                    call.Reply([](JsonWriter& writer) {
                        writer.BeginObject();
                        writer.Member("pong", true);
                        writer.EndObject();
                    });
                });
                service.RegisterHandler("echo", [this](ControlCall& call) {
                    ++echoCalls;
                    call.Reply([&call](JsonWriter& writer) { writer.Raw(call.Params().Raw()); });
                });
            }

            void TearDown() override {
                server.Stop();
                service.Shutdown();
            }

            uint16_t StartServer() {
                const auto port = server.Start(0);
                EXPECT_TRUE(port.has_value()) << (port.has_value() ? "" : port.error().message.c_str());
                return port.value_or(0);
            }

            Optional<TestClient> OpenClient(uint16_t port) {
                return TestClient::Open(port, [this] { service.Drain(); });
            }

            /// A connected client that finished the handshake
            Optional<TestClient> Connect(uint16_t port) {
                auto client = OpenClient(port);
                if (client && !client->Handshake(port)) {
                    ADD_FAILURE() << "the handshake was not accepted";
                    return std::nullopt;
                }
                return client;
            }

            Response Call(TestClient& client, const String& request) {
                client.SendText(request);
                const auto frame = client.WaitForFrame();
                if (!frame) {
                    ADD_FAILURE() << "no response to " << request;
                    return {};
                }
                EXPECT_EQ(frame->opcode, WebSocketOpcode::kText);
                return ParseResponse(frame->payload);
            }

            ControlService service;
            WebSocketServer server{service};
            std::atomic<int> echoCalls{0};
        };

    }  // namespace

    TEST_F(WebSocketServerTest, StartReportsTheChosenPort) {
        EXPECT_FALSE(server.IsRunning());
        EXPECT_EQ(server.GetPort(), 0);

        const uint16_t port = StartServer();
        EXPECT_NE(port, 0);
        EXPECT_TRUE(server.IsRunning());
        EXPECT_EQ(server.GetPort(), port);
    }

    TEST_F(WebSocketServerTest, StopIsHarmlessWithoutStartAndTwice) {
        server.Stop();
        StartServer();
        server.Stop();
        server.Stop();
        EXPECT_FALSE(server.IsRunning());
        EXPECT_EQ(server.GetPort(), 0);
    }

    TEST_F(WebSocketServerTest, CanBeStartedAgainAfterStop) {
        StartServer();
        server.Stop();
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());
        EXPECT_TRUE(Call(*client, Request(1, "ping")).ok);
    }

    TEST_F(WebSocketServerTest, SecondServerOnATakenPortFailsToStart) {
        const uint16_t port = StartServer();

        ControlService otherService;
        WebSocketServer other(otherService);
        const auto result = other.Start(port);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, RemoteControlErrors::kListenFailed);
        EXPECT_NE(result.error().message.find("127.0.0.1"), String::npos);
        EXPECT_FALSE(other.IsRunning());
        otherService.Shutdown();
    }

    TEST_F(WebSocketServerTest, StartingARunningServerIsAnError) {
        StartServer();
        const auto again = server.Start(0);
        ASSERT_FALSE(again.has_value());
        EXPECT_EQ(again.error().code, RemoteControlErrors::kAlreadyRunning);
    }

    TEST_F(WebSocketServerTest, HandshakeSwitchesProtocols) {
        const uint16_t port = StartServer();
        auto client = OpenClient(port);
        ASSERT_TRUE(client.has_value());

        client->Send(HandshakeRequest(port));
        const String response = client->ReadHttpResponse();
        EXPECT_TRUE(StringView(response).starts_with("HTTP/1.1 101 Switching Protocols\r\n")) << response;
        EXPECT_NE(response.find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"), String::npos) << response;
    }

    TEST_F(WebSocketServerTest, HandshakeMayArriveInPieces) {
        const uint16_t port = StartServer();
        auto client = OpenClient(port);
        ASSERT_TRUE(client.has_value());

        const String request = HandshakeRequest(port);
        client->Send(request.substr(0, 20));
        std::this_thread::sleep_for(20ms);
        client->Send(request.substr(20));
        EXPECT_TRUE(StringView(client->ReadHttpResponse()).starts_with("HTTP/1.1 101 "));
    }

    TEST_F(WebSocketServerTest, RequestGetsItsResponse) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        const Response response = Call(*client, Request(7, "ping"));
        EXPECT_TRUE(response.ok);
        EXPECT_EQ(response.id, 7);
        const JsonView result = response.reply.Result();
        ASSERT_TRUE(result.IsObject());
        EXPECT_TRUE(BoolOf(result, "pong").value_or(false));
    }

    TEST_F(WebSocketServerTest, UnknownMethodIsAnErrorResponseAndTheConnectionLives) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        const Response failed = Call(*client, Request(1, "no_such_method"));
        EXPECT_FALSE(failed.ok);
        EXPECT_EQ(failed.errorCode, ControlErrors::kUnknownMethod);
        EXPECT_TRUE(Call(*client, Request(2, "ping")).ok);
    }

    TEST_F(WebSocketServerTest, PipelinedRequestsAreAnsweredInOrder) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        constexpr int kRequests = 50;
        Vector<uint8_t> batch;
        for (int id = 1; id <= kRequests; ++id) {
            const String text = Request(id, "echo", Format("{{\"n\":{}}}", id));
            const auto frame = EncodeTextFrame(text, kMask);
            batch.insert(batch.end(), frame.begin(), frame.end());
        }
        client->Send(AsBytes(batch));

        for (int id = 1; id <= kRequests; ++id) {
            const auto frame = client->WaitForFrame();
            ASSERT_TRUE(frame.has_value()) << "response " << id << " is missing";
            const Response response = ParseResponse(frame->payload);
            EXPECT_TRUE(response.ok);
            EXPECT_EQ(response.id, id);
        }
        EXPECT_EQ(echoCalls.load(), kRequests);
    }

    TEST_F(WebSocketServerTest, RequestInTwoFragmentsIsPutTogether) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        const String text = Request(3, "ping");
        const String first = text.substr(0, 10);
        const String second = text.substr(10);
        client->Send(AsBytes(EncodeFrame(WebSocketOpcode::kText, AsBytes(first), kMask, /*fin=*/false)));
        client->Send(AsBytes(EncodeFrame(WebSocketOpcode::kContinuation, AsBytes(second), kMask, /*fin=*/true)));

        const auto frame = client->WaitForFrame();
        ASSERT_TRUE(frame.has_value());
        const Response response = ParseResponse(frame->payload);
        EXPECT_TRUE(response.ok);
        EXPECT_EQ(response.id, 3);
    }

    TEST_F(WebSocketServerTest, GarbageGetsAParseErrorAndTheConnectionLives) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        for (const char* garbage : {"not json", "{", "[1,2", "", "{\"id\":1}", "\xff\xfe"}) {
            const Response failed = Call(*client, garbage);
            EXPECT_FALSE(failed.ok) << garbage;
            EXPECT_FALSE(failed.errorCode.empty()) << garbage;
        }
        EXPECT_TRUE(Call(*client, Request(9, "ping")).ok);
    }

    TEST_F(WebSocketServerTest, PingFrameIsAnsweredWithAPongOfTheSamePayload) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        const String payload = "are you there";
        client->Send(AsBytes(EncodeFrame(WebSocketOpcode::kPing, AsBytes(payload), kMask)));
        const auto frame = client->WaitForFrame();
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->opcode, WebSocketOpcode::kPong);
        EXPECT_EQ(frame->payload, payload);
    }

    TEST_F(WebSocketServerTest, CloseFrameIsEchoedAndTheConnectionEnds) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        client->Send(AsBytes(EncodeCloseFrame(WebSocketCloseCode::kNormal, "bye", kMask)));
        const auto frame = client->WaitForFrame();
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->opcode, WebSocketOpcode::kClose);
        EXPECT_EQ(CloseCodeOf(*frame), WebSocketCloseCode::kNormal);
        EXPECT_TRUE(client->WaitForEndOfStream());
    }

    TEST_F(WebSocketServerTest, BinaryMessageEndsTheConnectionWithUnsupportedData) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        client->Send(AsBytes(EncodeFrame(WebSocketOpcode::kBinary, AsBytes(String("\x01\x02")), kMask)));
        const auto frame = client->WaitForFrame();
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->opcode, WebSocketOpcode::kClose);
        EXPECT_EQ(CloseCodeOf(*frame), WebSocketCloseCode::kUnsupportedData);
        EXPECT_TRUE(client->WaitForEndOfStream());
    }

    TEST_F(WebSocketServerTest, UnmaskedFrameEndsTheConnectionWithAProtocolError) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        client->Send(AsBytes(EncodeTextFrame(Request(1, "ping").c_str())));
        const auto frame = client->WaitForFrame();
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->opcode, WebSocketOpcode::kClose);
        EXPECT_EQ(CloseCodeOf(*frame), WebSocketCloseCode::kProtocolError);
        EXPECT_TRUE(client->WaitForEndOfStream());
    }

    TEST_F(WebSocketServerTest, MessageOverTheLimitEndsTheConnectionWithTooBig) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        // Only the header of a frame that announces more than the limit: the server must not wait for the payload
        const uint64_t length = ControlService::kMaxRequestBytes + 1;
        Vector<uint8_t> header = {0x81, 0xFF};
        for (int shift = 56; shift >= 0; shift -= 8) {
            header.push_back(static_cast<uint8_t>(length >> shift));
        }
        header.insert(header.end(), kMask.data(), kMask.data() + kMask.size());
        client->Send(AsBytes(header));

        const auto frame = client->WaitForFrame();
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->opcode, WebSocketOpcode::kClose);
        EXPECT_EQ(CloseCodeOf(*frame), WebSocketCloseCode::kMessageTooBig);
    }

    TEST_F(WebSocketServerTest, RequestOfTheLimitSizeIsAnswered) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        // A request that is exactly at the limit is passed on; the answer to it is not a transport matter
        const String prefix = "{\"id\":1,\"method\":\"echo\",\"params\":{\"pad\":\"";
        const String suffix = "\"}}";
        const String request = Format("{}{}{}", prefix, String(ControlService::kMaxRequestBytes - prefix.size() - suffix.size(), 'x'), suffix);
        ASSERT_EQ(request.size(), ControlService::kMaxRequestBytes);

        const Response response = Call(*client, request);
        EXPECT_TRUE(response.ok);
        EXPECT_EQ(echoCalls.load(), 1);
    }

    TEST_F(WebSocketServerTest, ForeignOriginIsRefusedAndNothingReachesTheQueue) {
        const uint16_t port = StartServer();
        auto client = OpenClient(port);
        ASSERT_TRUE(client.has_value());

        client->Send(HandshakeRequest(port, "Origin: http://evil.example\r\n"));
        const String response = client->ReadHttpResponse();
        EXPECT_TRUE(StringView(response).starts_with("HTTP/1.1 403 Forbidden\r\n")) << response;

        // A request in the same breath is not read: the connection is over
        client->SendText(Request(1, "echo"));
        EXPECT_TRUE(client->WaitForEndOfStream());
        EXPECT_EQ(echoCalls.load(), 0);
    }

    TEST_F(WebSocketServerTest, LoopbackOriginIsAccepted) {
        const uint16_t port = StartServer();
        auto client = OpenClient(port);
        ASSERT_TRUE(client.has_value());

        client->Send(HandshakeRequest(port, "Origin: http://localhost:3000\r\n"));
        EXPECT_TRUE(StringView(client->ReadHttpResponse()).starts_with("HTTP/1.1 101 "));
    }

    TEST_F(WebSocketServerTest, ForeignHostIsRefused) {
        const uint16_t port = StartServer();
        auto client = OpenClient(port);
        ASSERT_TRUE(client.has_value());

        client->Send(HandshakeRequest(port, "", Format("rebound.example.com:{}", port)));
        EXPECT_TRUE(StringView(client->ReadHttpResponse()).starts_with("HTTP/1.1 403 Forbidden\r\n"));
    }

    TEST_F(WebSocketServerTest, PlainHttpRequestIsAnsweredWithAnError) {
        const uint16_t port = StartServer();
        auto client = OpenClient(port);
        ASSERT_TRUE(client.has_value());

        client->Send(String("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"));
        EXPECT_TRUE(StringView(client->ReadHttpResponse()).starts_with("HTTP/1.1 400 Bad Request\r\n"));
    }

    TEST_F(WebSocketServerTest, WrongVersionIsAskedToUseThirteen) {
        const uint16_t port = StartServer();
        auto client = OpenClient(port);
        ASSERT_TRUE(client.has_value());

        String request = HandshakeRequest(port);
        request.replace(request.find("Version: 13"), 11, "Version: 8");
        client->Send(request);
        const String response = client->ReadHttpResponse();
        EXPECT_TRUE(StringView(response).starts_with("HTTP/1.1 426 Upgrade Required\r\n")) << response;
        EXPECT_NE(response.find("Sec-WebSocket-Version: 13\r\n"), String::npos);
    }

    TEST_F(WebSocketServerTest, FifthConnectionIsRefusedAsBusy) {
        const uint16_t port = StartServer();

        Vector<TestClient> clients;
        for (size_t i = 0; i < WebSocketServer::kMaxConnections; ++i) {
            auto client = Connect(port);
            ASSERT_TRUE(client.has_value());
            clients.push_back(std::move(*client));
        }

        auto fifth = OpenClient(port);
        ASSERT_TRUE(fifth.has_value());
        fifth->Send(HandshakeRequest(port));
        const String response = fifth->ReadHttpResponse();
        EXPECT_TRUE(StringView(response).starts_with("HTTP/1.1 503 Service Unavailable\r\n")) << response;

        // The four are not affected
        for (TestClient& client : clients) {
            EXPECT_TRUE(Call(client, Request(1, "ping")).ok);
        }
    }

    TEST_F(WebSocketServerTest, SlotOfAClosedConnectionIsFreedForTheNextClient) {
        const uint16_t port = StartServer();

        // More sequential clients than there are slots: every one has to find its slot free again
        for (size_t round = 0; round < WebSocketServer::kMaxConnections * 3; ++round) {
            ASSERT_TRUE(WaitForHandshakeAccepted(port)) << "round " << round;
        }
    }

    TEST_F(WebSocketServerTest, PublishedEventReachesEveryOpenClient) {
        const uint16_t port = StartServer();
        auto first = Connect(port);
        auto second = Connect(port);
        ASSERT_TRUE(first.has_value());
        ASSERT_TRUE(second.has_value());

        service.Publish("state_changed", [](JsonWriter& writer) {
            writer.BeginObject();
            writer.Member("version", 5);
            writer.EndObject();
        });

        for (TestClient* client : {&*first, &*second}) {
            const auto frame = client->WaitForFrame();
            ASSERT_TRUE(frame.has_value());
            EXPECT_EQ(frame->opcode, WebSocketOpcode::kText);
            const ControlReply event(StringView(frame->payload.c_str(), frame->payload.size()));
            ASSERT_TRUE(event.View().IsObject());
            EXPECT_EQ(StringOf(event.View(), "event"), "state_changed");
            const JsonView eventData = MemberOf(event.View(), "data");
            ASSERT_TRUE(eventData.IsObject());
            EXPECT_EQ(IntOf(eventData, "version").value_or(-1), 5);
        }
    }

    TEST_F(WebSocketServerTest, EventsAndAResponseOfOneConnectionKeepTheOrderTheyWereQueuedIn) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        service.Publish("first", WriteEmptyObject);
        client->SendText(Request(7, "ping"));
        service.Publish("second", WriteEmptyObject);

        // The request is answered only when the main thread drains, which the waiting client does after both events are queued
        Vector<String> seen;
        for (int i = 0; i < 3; ++i) {
            const auto frame = client->WaitForFrame();
            ASSERT_TRUE(frame.has_value());
            const ControlReply parsed(StringView(frame->payload.c_str(), frame->payload.size()));
            ASSERT_TRUE(parsed.View().IsObject());
            seen.push_back(parsed.View().Find("event") ? StringOf(parsed.View(), "event") : Format("response:{}", IntOf(parsed.View(), "id").value_or(-1)));
        }
        EXPECT_EQ(seen, (Vector<String>{"first", "second", "response:7"}));
    }

    TEST_F(WebSocketServerTest, NoEventsAreSentAfterStop) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        server.Stop();
        service.Publish("state_changed", WriteEmptyObject);  // the sink is gone: nothing to send to, nothing to crash
        EXPECT_TRUE(client->WaitForEndOfStream());
    }

    TEST_F(WebSocketServerTest, StopEndsOpenAndUnfinishedConnections) {
        const uint16_t port = StartServer();
        // A client that connected but never finishes its handshake holds a reader thread in the 5 s wait
        auto silent = OpenClient(port);
        ASSERT_TRUE(silent.has_value());
        auto halfway = OpenClient(port);
        ASSERT_TRUE(halfway.has_value());
        halfway->Send(String("GET / HTT"));
        // Accepted after the two above: its handshake proves they were taken
        auto open = Connect(port);
        ASSERT_TRUE(open.has_value());

        server.Stop();

        EXPECT_TRUE(open->WaitForEndOfStream());
        EXPECT_TRUE(silent->WaitForEndOfStream());
        EXPECT_TRUE(halfway->WaitForEndOfStream());
    }

    TEST_F(WebSocketServerTest, RequestsAfterServiceShutdownAreAnsweredShuttingDown) {
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        service.Shutdown();
        const Response response = Call(*client, Request(4, "ping"));
        EXPECT_FALSE(response.ok);
        EXPECT_EQ(response.id, 4);
        EXPECT_EQ(response.errorCode, ControlErrors::kShuttingDown);
    }

    TEST_F(WebSocketServerTest, ClientThatLeavesWhileItsRequestIsPendingDoesNotHarmTheServer) {
        const uint16_t port = StartServer();
        {
            auto client = Connect(port);
            ASSERT_TRUE(client.has_value());
            client->SendText(Request(1, "echo"));
            // The client is destroyed here, before the main thread has drained the request
        }

        // The request runs, its response has nowhere to go, and the server still works
        ASSERT_TRUE(WaitUntil(service, [&] { return echoCalls.load() == 1; }));
        auto other = Connect(port);
        ASSERT_TRUE(other.has_value());
        EXPECT_TRUE(Call(*other, Request(2, "ping")).ok);
    }

    TEST_F(WebSocketServerTest, EveryConnectionIsAClientOfItsOwnUntilItEnds) {
        Vector<IntrusivePtr<ControlClient>> askers;
        service.RegisterHandler("who", [&askers](ControlCall& call) {
            askers.push_back(IntrusivePtr<ControlClient>(call.GetClient()));
            call.ReplyEmpty();
        });
        const uint16_t port = StartServer();
        auto first = Connect(port);
        auto second = Connect(port);
        ASSERT_TRUE(first.has_value());
        ASSERT_TRUE(second.has_value());

        ASSERT_TRUE(Call(*first, Request(1, "who")).ok);
        ASSERT_TRUE(Call(*second, Request(2, "who")).ok);
        ASSERT_TRUE(Call(*first, Request(3, "who")).ok);

        ASSERT_EQ(askers.size(), 3u);
        ASSERT_TRUE(askers[0]);
        ASSERT_TRUE(askers[1]);
        EXPECT_EQ(askers[0].Get(), askers[2].Get());
        EXPECT_NE(askers[0]->GetId(), askers[1]->GetId());
        EXPECT_FALSE(askers[0]->IsLocal());
        EXPECT_TRUE(askers[0]->IsConnected());
        EXPECT_TRUE(askers[1]->IsConnected());

        second->Drop();
        ASSERT_TRUE(WaitUntil(service, [&] { return !askers[1]->IsConnected(); }));
        EXPECT_TRUE(askers[0]->IsConnected());

        server.Stop();
        service.Drain();
        EXPECT_FALSE(askers[0]->IsConnected());
    }

    TEST_F(WebSocketServerTest, ClientCountFollowsTheOpenConnections) {
        EXPECT_EQ(server.GetClientCount(), 0u);
        const uint16_t port = StartServer();
        EXPECT_EQ(server.GetClientCount(), 0u);

        auto first = Connect(port);
        ASSERT_TRUE(first.has_value());
        ASSERT_TRUE(WaitUntil(service, [&] { return server.GetClientCount() == 1; }));

        auto second = Connect(port);
        ASSERT_TRUE(second.has_value());
        ASSERT_TRUE(WaitUntil(service, [&] { return server.GetClientCount() == 2; }));

        second->Drop();
        ASSERT_TRUE(WaitUntil(service, [&] { return server.GetClientCount() == 1; }));

        first->Drop();
        ASSERT_TRUE(WaitUntil(service, [&] { return server.GetClientCount() == 0; }));
    }

    TEST_F(WebSocketServerTest, ClientCountIsZeroAfterStop) {
        const uint16_t port = StartServer();
        auto first = Connect(port);
        auto second = Connect(port);
        ASSERT_TRUE(first.has_value());
        ASSERT_TRUE(second.has_value());
        ASSERT_TRUE(WaitUntil(service, [&] { return server.GetClientCount() == 2; }));

        server.Stop();
        EXPECT_EQ(server.GetClientCount(), 0u);
    }

    TEST_F(WebSocketServerTest, AResponseOverTheSendQueueIsAnErrorUnderItsIdAndTheConnectionLives) {
        service.RegisterHandler("big", [](ControlCall& call) { call.Reply([](JsonWriter& writer) { writer.Value(StringView(String(WebSocketServer::kMaxOutboxBytes, 'x'))); }); });
        const uint16_t port = StartServer();
        auto client = Connect(port);
        ASSERT_TRUE(client.has_value());

        for (const char* id : {"7", R"("a\"b\\")"}) {
            client->SendText(Format(R"({{"id":{},"method":"big"}})", id));
            const auto frame = client->WaitForFrame();
            ASSERT_TRUE(frame.has_value()) << id;
            EXPECT_EQ(ParseResponse(frame->payload).errorCode, ControlErrors::kResponseTooLarge) << id;
            EXPECT_NE(frame->payload.find(Format(R"("id":{},"ok":false)", id)), String::npos) << frame->payload;
        }

        EXPECT_TRUE(Call(*client, Request(8, "ping")).ok);
    }

    TEST_F(WebSocketServerTest, TwoClientsGetTheirOwnResponses) {
        const uint16_t port = StartServer();
        auto first = Connect(port);
        auto second = Connect(port);
        ASSERT_TRUE(first.has_value());
        ASSERT_TRUE(second.has_value());

        first->SendText(Request(100, "echo"));
        second->SendText(Request(200, "echo"));

        const auto firstFrame = first->WaitForFrame();
        const auto secondFrame = second->WaitForFrame();
        ASSERT_TRUE(firstFrame.has_value());
        ASSERT_TRUE(secondFrame.has_value());
        EXPECT_EQ(ParseResponse(firstFrame->payload).id, 100);
        EXPECT_EQ(ParseResponse(secondFrame->payload).id, 200);
    }

}  // namespace BECore::Tests
