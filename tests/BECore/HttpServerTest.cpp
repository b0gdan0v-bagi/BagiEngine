#include <BECore/HttpTestClient.h>
#include <BECore/Threading/Mutex.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/Wait.h>
#include <RemoteControl/HttpServer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;

        constexpr StringView kToken = "0123456789abcdef";

        String Request(StringView body, StringView token = kToken) {
            return MakeMcpPost(body, token);
        }

        String Exchange(uint16_t port, StringView request) {
            Socket client = ConnectLocal(port);
            EXPECT_TRUE(client.SendAll(BytesOfText(request)));
            return ReadToEnd(client);
        }

        HttpLocalPolicy Policy() {
            HttpLocalPolicy policy;
            policy.acceptsToken = [](StringView token) { return IsSameSecret(token, kToken); };
            return policy;
        }

        HttpServerHandler Echo(std::atomic<int>& calls) {
            HttpServerHandler handler;
            handler.answer = [&calls](const HttpRequest& request) {
                ++calls;
                HttpResponse response;
                response.headers.push_back({"Content-Type", "application/json"});
                response.body = request.body;
                return response;
            };
            return handler;
        }

        uint16_t StartOnAFreePort(HttpServer& server) {
            const auto port = server.Start(0);
            EXPECT_TRUE(port.has_value()) << (port ? "" : port.error().message.c_str());
            return port.value_or(0);
        }

    }  // namespace

    TEST(HttpServerTest, ARequestIsAnsweredAndTheConnectionEnds) {
        std::atomic<int> calls{0};
        HttpServer server({}, Policy(), Echo(calls));
        const uint16_t port = StartOnAFreePort(server);

        const String response = Exchange(port, Request("{\"ping\":1}"));

        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kOk)) << response.c_str();
        EXPECT_NE(response.find("\r\nContent-Type: application/json\r\n"), String::npos);
        EXPECT_TRUE(StringView(response).ends_with("\r\n\r\n{\"ping\":1}")) << response.c_str();
    }

    TEST(HttpServerTest, ARefusedRequestNeverReachesTheHandler) {
        std::atomic<int> calls{0};
        HttpServer server({}, Policy(), Echo(calls));
        const uint16_t port = StartOnAFreePort(server);

        // The body is still unread when the answer goes out, and the client gets the whole answer
        const String response = Exchange(port, Request("{\"ping\":1}", "wrong"));
        server.Stop();

        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kUnauthorized)) << response.c_str();
        EXPECT_EQ(calls.load(), 0);
    }

    TEST(HttpServerTest, TheGetOfAClientThatLooksForAnEventStreamIsNoWarning) {
        std::atomic<int> calls{0};
        const LogRecorder log;
        HttpServer server({}, Policy(), Echo(calls));
        const uint16_t port = StartOnAFreePort(server);

        const String response = Exchange(port, Format("GET /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer {}\r\n\r\n", kToken));
        server.Stop();
        LogEvent::Flush();

        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kMethodNotAllowed)) << response.c_str();
        EXPECT_NE(log.Find(LogLevel::Info, {"405"}), nullptr);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"405"}), 0u);
    }

    TEST(HttpServerTest, ASilentClientIsDroppedAtTheDeadline) {
        std::atomic<int> calls{0};
        HttpServerSettings settings;
        settings.requestTimeout = 100ms;
        HttpServer server(std::move(settings), Policy(), Echo(calls));
        const uint16_t port = StartOnAFreePort(server);

        Socket client = ConnectLocal(port);
        EXPECT_TRUE(HasHttpStatus(ReadToEnd(client), HttpStatus::kRequestTimeout));
    }

    TEST(HttpServerTest, TheDeadlineIsForTheWholeRequest) {
        std::atomic<int> calls{0};
        HttpServerSettings settings;
        settings.requestTimeout = 300ms;
        HttpServer server(std::move(settings), Policy(), Echo(calls));
        const uint16_t port = StartOnAFreePort(server);

        // A byte now and then, far more often than the timeout: a timeout per read would never pass, and the head would end on its size
        Socket client = ConnectLocal(port);
        client.SetReceiveTimeout(5ms);
        String response;
        Array<uint8_t, 4096> chunk;
        ASSERT_TRUE(WaitUntil([&] {
            (void)client.SendAll(BytesOfText("a"));
            const auto received = client.Receive(Span<uint8_t>(chunk.data(), chunk.size()));
            if (received) {
                response.append(reinterpret_cast<const char*>(chunk.data()), *received);
            }
            return !received && received.error() != SocketError::TimedOut;
        }));
        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kRequestTimeout)) << response.c_str();
    }

    TEST(HttpServerTest, AClientOverTheCapIsToldTheServerIsBusy) {
        std::atomic<int> calls{0};
        HttpServerSettings settings;
        settings.maxConnections = 1;
        HttpServer server(std::move(settings), Policy(), Echo(calls));
        const uint16_t port = StartOnAFreePort(server);

        Socket holder = ConnectLocal(port);  // says nothing, and keeps the one connection
        const String response = Exchange(port, Request("{}"));

        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kServiceUnavailable)) << response.c_str();
        EXPECT_EQ(calls.load(), 0);
    }

    TEST(HttpServerTest, AClientThatDoesNotReadLosesItsSlot) {
        std::atomic<int> calls{0};
        HttpServerSettings settings;
        settings.maxConnections = 1;
        settings.sendTimeout = 100ms;
        HttpServerHandler handler;
        handler.answer = [&calls](const HttpRequest&) {
            HttpResponse response;
            // The first answer is more than the buffers of a connection hold
            response.body = calls++ == 0 ? String(16 * 1024 * 1024, 'x') : String("small");
            return response;
        };
        HttpServer server(std::move(settings), Policy(), std::move(handler));
        const uint16_t port = StartOnAFreePort(server);

        Socket deaf = ConnectLocal(port);
        ASSERT_TRUE(deaf.SendAll(BytesOfText(Request("{}"))));
        ASSERT_TRUE(WaitUntil([&] { return calls.load() == 1; }));

        // Busy until the deaf client is cut
        EXPECT_TRUE(WaitUntil([&] { return StringView(Exchange(port, Request("{}"))).ends_with("small"); }));
    }

    TEST(HttpServerTest, StopWakesAHandlerThatWaitsForTheStoppingThread) {
        Mutex mutex{BE_LOCK_SITE("HttpServerTest wait")};
        ConditionVariable wakeUp;
        bool stopping = false;  // guarded by mutex
        std::atomic<bool> waiting{false};
        std::atomic<bool> woken{false};

        HttpServerHandler handler;
        handler.answer = [&](const HttpRequest&) {
            UniqueLock lock(mutex);
            waiting = true;
            // The limit makes a server that joins before it wakes fail here instead of hanging
            woken = wakeUp.wait_for(lock, kWaitLimit, [&] { return stopping; });
            return HttpResponse{};
        };
        handler.wake = [&] {
            {
                LockGuard lock(mutex);
                stopping = true;
            }
            wakeUp.notify_all();
        };
        HttpServer server({}, Policy(), std::move(handler));
        const uint16_t port = StartOnAFreePort(server);

        Socket client = ConnectLocal(port);
        ASSERT_TRUE(client.SendAll(BytesOfText(Request("{}"))));
        const bool reached = WaitUntil([&] { return waiting.load(); });
        server.Stop();

        EXPECT_TRUE(reached);
        EXPECT_TRUE(woken.load());
        EXPECT_FALSE(server.IsRunning());
    }

    TEST(HttpServerTest, StopLetsAnAnswerUnderWayReachItsClient) {
        Mutex mutex{BE_LOCK_SITE("HttpServerTest answer")};
        ConditionVariable wakeUp;
        bool stopping = false;  // guarded by mutex
        std::atomic<bool> waiting{false};

        HttpServerHandler handler;
        handler.answer = [&](const HttpRequest&) {
            UniqueLock lock(mutex);
            waiting = true;
            wakeUp.wait_for(lock, kWaitLimit, [&] { return stopping; });
            HttpResponse response;
            response.body = "made while stopping";
            return response;
        };
        handler.wake = [&] {
            {
                LockGuard lock(mutex);
                stopping = true;
            }
            wakeUp.notify_all();
        };
        HttpServer server({}, Policy(), std::move(handler));
        const uint16_t port = StartOnAFreePort(server);
        Socket client = ConnectLocal(port);
        ASSERT_TRUE(client.SendAll(BytesOfText(Request("{}"))));
        const bool reached = WaitUntil([&] { return waiting.load(); });

        server.Stop();

        EXPECT_TRUE(reached);
        EXPECT_TRUE(StringView(ReadToEnd(client)).ends_with("made while stopping"));
    }

    TEST(HttpServerTest, StopEndsAConnectionThatIsStillSendingItsRequest) {
        std::atomic<int> calls{0};
        HttpServerSettings settings;
        settings.requestTimeout = std::chrono::duration_cast<std::chrono::milliseconds>(2 * kWaitLimit);
        HttpServer server(std::move(settings), Policy(), Echo(calls));
        const uint16_t port = StartOnAFreePort(server);
        Socket client = ConnectLocal(port);
        ASSERT_TRUE(client.SendAll(BytesOfText("POST /mcp HTTP/1.1\r\n")));
        // An answer to a later connection shows that the first one is accepted
        ASSERT_TRUE(HasHttpStatus(Exchange(port, Request("{}")), HttpStatus::kOk));

        server.Stop();

        EXPECT_EQ(ReadToEnd(client), "");
        EXPECT_EQ(server.GetPort(), 0);
    }

}  // namespace BECore::Tests
