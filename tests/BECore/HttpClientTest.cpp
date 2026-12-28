#include <BECore/Tls/FakeTlsStream.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/StringUtils.h>
#include <Common/Printers.h>
#include <Common/Wait.h>
#include <RemoteControl/HttpClient.h>
#include <RemoteControl/Socket.h>
#include <atomic>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;

        constexpr StringView kToken = "s3cret-token-value";
        constexpr std::chrono::milliseconds kShortDeadline{300};
        constexpr std::chrono::seconds kNeverTimeout{60};  // a deadline the test must not wait for: the thing under test has to end earlier
        constexpr std::chrono::seconds kEndedEarlierThan{20};
        constexpr std::chrono::milliseconds kReceiveSlice{20};

        /// What the scripted server has of the connection it took: the request it read and the way to answer it
        class ServerConnection {
        public:
            ServerConnection(Socket peer, bool tls) : _peer(std::move(peer)), _tls(tls) {}

            /// Reads the head and, by its `Content-Length`, the body of the request; false when it did not come whole in time, or the client
            /// ended the connection first. A test failure then, unless the request is not @p required
            bool ReadRequest(bool required = true) {
                bool whole = false;
                WaitUntil([&] {
                    Fill();
                    const size_t headEnd = _buffered.find("\r\n\r\n");
                    if (headEnd == String::npos) {
                        return _ended;
                    }
                    const size_t bodyAt = headEnd + 4;
                    const String length = HeaderOf(_buffered.substr(0, bodyAt), "Content-Length");
                    const size_t bodyBytes = length.empty() ? 0 : StringUtils::ParseNumber<size_t>(length).value_or(0);
                    if (_buffered.size() < bodyAt + bodyBytes) {
                        return _ended;
                    }
                    _head = _buffered.substr(0, bodyAt);
                    _body = _buffered.substr(bodyAt, bodyBytes);
                    whole = true;
                    return true;
                });
                if (!whole && required) {
                    ADD_FAILURE() << "no whole request";
                }
                return whole;
            }

            void Send(StringView text) {
                Vector<uint8_t> bytes(text.data(), text.data() + text.size());
                if (_tls) {
                    FakeTlsMask(bytes.data(), bytes.size());
                }
                EXPECT_TRUE(_peer.SendAll(Span<const uint8_t>(bytes.data(), bytes.size())));
            }

            /// True when the client ended the connection within @p limit
            bool WaitForClose(std::chrono::milliseconds limit = kWaitLimit) {
                return WaitUntil(
                    [&] {
                        Array<uint8_t, 256> sink;
                        const auto received = _peer.Receive(Span<uint8_t>(sink.data(), sink.size()));
                        return !received && received.error() != SocketError::TimedOut;
                    },
                    limit);
            }

            void Close() {
                _peer.ShutdownBoth();
                _peer.Close();
            }

            [[nodiscard]] const String& Head() const {
                return _head;
            }

            [[nodiscard]] const String& Body() const {
                return _body;
            }

            [[nodiscard]] String Header(const String& name) const {
                return HeaderOf(_head, name);
            }

        private:
            static String HeaderOf(const String& head, const String& name) {
                const String needle = Format("\r\n{}: ", name);
                const size_t at = head.find(needle);
                if (at == String::npos) {
                    return {};
                }
                const size_t start = at + needle.size();
                return head.substr(start, head.find("\r\n", start) - start);
            }

            void Fill() {
                Array<uint8_t, 4096> chunk;
                _peer.SetReceiveTimeout(kReceiveSlice);
                const auto received = _peer.Receive(Span<uint8_t>(chunk.data(), chunk.size()));
                if (received) {
                    if (_tls) {
                        FakeTlsMask(chunk.data(), *received);
                    }
                    _buffered.append(reinterpret_cast<const char*>(chunk.data()), *received);
                } else {
                    _ended = received.error() != SocketError::TimedOut;
                }
            }

            Socket _peer;
            bool _tls;
            bool _ended = false;
            String _buffered;
            String _head;
            String _body;
        };

        /// A server of one connection on a loopback port, answering by a script on a thread of its own
        class ScriptedServer {
        public:
            using Script = MoveOnlyFunction<void(ServerConnection&)>;

            struct Options {
                bool tls = false;
                /// A reason makes the fake handshake refuse the client; the script does not run then
                String rejectReason;
                /// Reads the request before the script runs
                bool readRequest = true;
                /// False for a client that may give up before it sends; the script does not run then
                bool requireRequest = true;
            };

            ScriptedServer(Script script, Options options) : _script(std::move(script)), _options(std::move(options)) {
                auto listener = Socket::Listen(0);
                EXPECT_TRUE(listener.has_value());
                if (listener) {
                    _listener = std::move(*listener);
                }
                _thread = std::thread([this] { Serve(); });
            }

            explicit ScriptedServer(Script script) : ScriptedServer(std::move(script), Options{}) {}

            ~ScriptedServer() {
                Join();
            }

            [[nodiscard]] HttpUrl Url(StringView path = "/") const {
                HttpUrl url;
                url.secure = _options.tls;
                url.host = "127.0.0.1";
                url.port = _listener.GetLocalPort();
                url.pathAndQuery = path;
                return url;
            }

            /// Waits for the server's thread and gives what it saw
            ServerConnection& Finish() {
                Join();
                return *_connection;
            }

            /// Whether a client connected at all; asked after Finish()
            [[nodiscard]] bool Accepted() const {
                return _accepted;
            }

            [[nodiscard]] bool ClientClosed() const {
                return _clientClosed;
            }

        private:
            void Serve() {
                Optional<Socket> peer;
                WaitUntil([&] {
                    auto accepted = _listener.Accept(kReceiveSlice);
                    if (accepted) {
                        peer = std::move(*accepted);
                    }
                    return peer.has_value() || _stop;
                });
                if (!peer) {
                    _connection = MakeUnique<ServerConnection>(Socket(), false);
                    return;
                }
                _accepted = true;
                bool admitted = true;
                if (_options.tls) {
                    FakeTlsServerSide tls;
                    admitted = tls.Handshake(*peer, _options.rejectReason);
                }
                _connection = MakeUnique<ServerConnection>(std::move(*peer), _options.tls);
                if (admitted) {
                    if (!_options.readRequest || _connection->ReadRequest(_options.requireRequest)) {
                        _script(*_connection);
                    }
                }
                _clientClosed = _connection->WaitForClose();
                _connection->Close();
            }

            void Join() {
                _stop = true;
                if (_thread.joinable()) {
                    _thread.join();
                }
            }

            Socket _listener;
            Script _script;
            Options _options;
            std::atomic<bool> _stop{false};
            std::atomic<bool> _clientClosed{false};
            std::atomic<bool> _accepted{false};
            UniquePtr<ServerConnection> _connection;
            std::thread _thread;
        };

        /// A TLS stream that connects to nothing, takes the request and fails its first Receive(), after @p beforeFailing
        class BreakingStream final : public ITlsStream {
        public:
            explicit BreakingStream(MoveOnlyFunction<void()> beforeFailing) : _beforeFailing(std::move(beforeFailing)) {}

            std::expected<void, String> Connect(const TlsConnectParams&) override {
                return {};
            }

            bool SendAll(Span<const uint8_t>) override {
                return true;
            }

            std::expected<size_t, SocketError> Receive(Span<uint8_t>) override {
                _beforeFailing();
                return std::unexpected(SocketError::Failed);
            }

            bool SetReceiveTimeout(std::chrono::milliseconds) override {
                return true;
            }

            void ShutdownBoth() override {}

            void Close() override {}

            bool IsValid() const override {
                return true;
            }

            String GetLastError() const override {
                return "TLS: broken";
            }

        private:
            MoveOnlyFunction<void()> _beforeFailing;
        };

        std::expected<HttpClientResponse, HttpClientError> SendOverBreakingStream(HttpClientSettings settings, MoveOnlyFunction<void()> beforeFailing, const std::atomic<bool>* cancel = nullptr) {
            settings.tls.factory = [&beforeFailing] { return UniquePtr<ITlsStream>(MakeUnique<BreakingStream>(std::move(beforeFailing))); };
            HttpUrl url;
            url.secure = true;
            url.host = "127.0.0.1";
            url.port = 443;
            url.pathAndQuery = "/";
            return HttpClient::Send(url, HttpClientRequest{}, settings, cancel);
        }

        HttpClientSettings Quick() {
            HttpClientSettings settings;
            settings.totalTimeout = std::chrono::seconds(20);
            return settings;
        }

        HttpClientSettings FakeTls() {
            HttpClientSettings settings = Quick();
            settings.tls.factory = FakeTlsFactory();
            return settings;
        }

        HttpClientRequest Get() {
            return HttpClientRequest{};
        }

        String Ok(StringView body, StringView headers = {}) {
            return Format("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: {}\r\n{}\r\n{}", body.size(), headers, body);
        }

        void ExpectNoToken(const HttpClientError& error) {
            EXPECT_EQ(StringView(error.text).find(kToken), StringView::npos) << error.text;
            EXPECT_FALSE(error.text.empty());
        }

    }  // namespace

    // ---- the address

    TEST(HttpClientTest, AnAddressIsSplitLikeAWebSocketOne) {
        const auto plain = ParseHttpUrl("http://Store.Example/api/v1/entries?status=open");
        ASSERT_TRUE(plain.has_value());
        EXPECT_FALSE(plain->secure);
        EXPECT_EQ(plain->host, "store.example");
        EXPECT_EQ(plain->port, 80);
        EXPECT_EQ(plain->pathAndQuery, "/api/v1/entries?status=open");
        EXPECT_EQ(GetHostHeader(*plain), "store.example");

        const auto secure = ParseHttpUrl("HTTPS://127.0.0.1:8443?x=1");
        ASSERT_TRUE(secure.has_value());
        EXPECT_TRUE(secure->secure);
        EXPECT_EQ(secure->port, 8443);
        EXPECT_EQ(secure->pathAndQuery, "/?x=1");
        EXPECT_EQ(GetHostHeader(*secure), "127.0.0.1:8443");

        const auto defaultSecure = ParseHttpUrl("https://store.example");
        ASSERT_TRUE(defaultSecure.has_value());
        EXPECT_EQ(defaultSecure->port, 443);
        EXPECT_EQ(defaultSecure->pathAndQuery, "/");
    }

    TEST(HttpClientTest, AnAddressThatIsNotPlainlyHttpIsRefused) {
        EXPECT_FALSE(ParseHttpUrl("store.example/a"));
        EXPECT_FALSE(ParseHttpUrl("ws://store.example/"));
        EXPECT_FALSE(ParseHttpUrl("wss://store.example/"));
        EXPECT_FALSE(ParseHttpUrl("ftp://store.example/"));
        EXPECT_FALSE(ParseHttpUrl("http://user@store.example/"));
        EXPECT_FALSE(ParseHttpUrl("http://[::1]:80/"));
        EXPECT_FALSE(ParseHttpUrl("http://store.example/a#top"));
        EXPECT_FALSE(ParseHttpUrl("http://store.example/a b"));
        EXPECT_FALSE(ParseHttpUrl("http://store.example:0/"));
        EXPECT_FALSE(ParseHttpUrl("http:///a"));
        EXPECT_FALSE(ParseHttpUrl(Format("http://store.example/{}", String(3000, 'a'))));
    }

    // ---- one exchange

    TEST(HttpClientTest, AnAnswerWithALengthIsReadAndTheTokenGoesOnlyInAuthorization) {
        ScriptedServer server([](ServerConnection& connection) { connection.Send(Ok("{\"a\":1}", "ETag: \"v7\"\r\n")); });
        HttpClientRequest request = Get();
        request.bearerToken = kToken;

        const auto response = HttpClient::Send(server.Url("/api/v1/entries?status=open"), request, Quick());

        ASSERT_TRUE(response.has_value()) << response.error().text;
        EXPECT_EQ(response->status, 200);
        EXPECT_EQ(response->body, "{\"a\":1}");
        EXPECT_EQ(response->etag, "\"v7\"");
        EXPECT_EQ(response->contentType, "application/json");
        const ServerConnection& seen = server.Finish();
        EXPECT_TRUE(StringView(seen.Head()).starts_with("GET /api/v1/entries?status=open HTTP/1.1\r\n"));
        EXPECT_EQ(seen.Header("Host"), Format("127.0.0.1:{}", server.Url().port));
        EXPECT_EQ(seen.Header("Authorization"), Format("Bearer {}", kToken));
        EXPECT_EQ(StringView(seen.Head()).find(kToken), StringView(seen.Head()).rfind(kToken)) << "the token is in the head once";
        EXPECT_TRUE(server.ClientClosed()) << "the stream is closed once the answer is read";
    }

    TEST(HttpClientTest, ALoopbackNameIsTrustedWithATokenOverPlainHttp) {
        ScriptedServer server([](ServerConnection& connection) { connection.Send(Ok("ok")); });
        HttpUrl url = server.Url("/");
        url.host = "localhost";
        HttpClientRequest request = Get();
        request.bearerToken = kToken;

        const auto response = HttpClient::Send(url, request, Quick());

        ASSERT_TRUE(response.has_value()) << response.error().text;
        EXPECT_EQ(server.Finish().Header("Host"), Format("localhost:{}", url.port));
    }

    TEST(HttpClientTest, APostSendsItsBody) {
        ScriptedServer server([](ServerConnection& connection) { connection.Send(Ok("{}")); });
        HttpClientRequest request;
        request.method = "POST";
        request.body = "{\"id\":\"x\"}";
        request.headers.push_back({"Content-Type", "application/json"});

        const auto response = HttpClient::Send(server.Url("/api/v1/entries"), request, Quick());

        ASSERT_TRUE(response.has_value()) << response.error().text;
        const ServerConnection& seen = server.Finish();
        EXPECT_TRUE(StringView(seen.Head()).starts_with("POST /api/v1/entries HTTP/1.1\r\n"));
        EXPECT_EQ(seen.Header("Content-Length"), "10");
        EXPECT_EQ(seen.Body(), "{\"id\":\"x\"}");
    }

    TEST(HttpClientTest, AChunkedAnswerIsJoined) {
        ScriptedServer server([](ServerConnection& connection) {
            connection.Send("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nWiki\r\n");
            connection.Send("5;ext=1\r\npedia\r\n0\r\nX-Trailer: 1\r\n\r\n");
        });

        const auto response = HttpClient::Send(server.Url(), Get(), Quick());

        ASSERT_TRUE(response.has_value()) << response.error().text;
        EXPECT_EQ(response->body, "Wikipedia");
    }

    TEST(HttpClientTest, ABodyWithoutALengthEndsWithTheServersClose) {
        ScriptedServer server([](ServerConnection& connection) {
            connection.Send("HTTP/1.1 200 OK\r\n\r\npart one, ");
            connection.Send("part two");
            connection.Close();
        });

        const auto response = HttpClient::Send(server.Url(), Get(), Quick());

        ASSERT_TRUE(response.has_value()) << response.error().text;
        EXPECT_EQ(response->body, "part one, part two");
    }

    TEST(HttpClientTest, ANotModifiedAnswerComesBackToTheETagTheCallerSent) {
        ScriptedServer server([](ServerConnection& connection) { connection.Send("HTTP/1.1 304 Not Modified\r\nETag: \"v7\"\r\n\r\n"); });
        HttpClientRequest request = Get();
        request.headers.push_back({"If-None-Match", "\"v7\""});

        const auto response = HttpClient::Send(server.Url(), request, Quick());

        ASSERT_TRUE(response.has_value()) << response.error().text;
        EXPECT_EQ(response->status, 304);
        EXPECT_EQ(response->etag, "\"v7\"");
        EXPECT_TRUE(response->body.empty());
        EXPECT_EQ(server.Finish().Header("If-None-Match"), "\"v7\"");
    }

    TEST(HttpClientTest, ARefusalWithABodyIsAnAnswerNotAnError) {
        ScriptedServer server([](ServerConnection& connection) { connection.Send("HTTP/1.1 422 Unprocessable Entity\r\nContent-Length: 27\r\n\r\n{\"detail\":\"unknown tag x\"}\n"); });

        const auto response = HttpClient::Send(server.Url(), Get(), Quick());

        ASSERT_TRUE(response.has_value()) << response.error().text;
        EXPECT_EQ(response->status, 422);
        EXPECT_EQ(response->body, "{\"detail\":\"unknown tag x\"}\n");
    }

    TEST(HttpClientTest, ARedirectIsAProtocolErrorAndIsNotFollowed) {
        ScriptedServer server([](ServerConnection& connection) { connection.Send("HTTP/1.1 302 Found\r\nLocation: http://elsewhere.example/\r\nContent-Length: 0\r\n\r\n"); });

        const auto response = HttpClient::Send(server.Url(), Get(), Quick());

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Protocol);
    }

    // ---- the limits

    TEST(HttpClientTest, ABodyOverTheCapIsTooLargeAsSoonAsItIsAnnounced) {
        ScriptedServer server([](ServerConnection& connection) { connection.Send("HTTP/1.1 200 OK\r\nContent-Length: 100000000\r\n\r\nabc"); });
        HttpClientSettings settings = Quick();
        settings.maxBodyBytes = 64;

        const auto response = HttpClient::Send(server.Url(), Get(), settings);

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::TooLarge);
    }

    TEST(HttpClientTest, AChunkedBodyOverTheCapIsTooLarge) {
        ScriptedServer server(
            [](ServerConnection& connection) { connection.Send(Format("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n40\r\n{}\r\n40\r\n{}\r\n0\r\n\r\n", String(64, 'a'), String(64, 'b'))); });
        HttpClientSettings settings = Quick();
        settings.maxBodyBytes = 100;

        const auto response = HttpClient::Send(server.Url(), Get(), settings);

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::TooLarge);
    }

    TEST(HttpClientTest, AnAnswerThatIsNotHttpIsAProtocolErrorThatQuotesNothingOfTheServer) {
        ScriptedServer server([](ServerConnection& connection) { connection.Send(Format("SECRET {} nonsense\r\n\r\n", kToken)); });
        HttpClientRequest request = Get();
        request.bearerToken = kToken;

        const auto response = HttpClient::Send(server.Url(), request, Quick());

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Protocol);
        ExpectNoToken(response.error());
        EXPECT_EQ(response.error().text.find("SECRET"), String::npos);
    }

    TEST(HttpClientTest, AnAnswerThatEndsInTheMiddleOfTheBodyIsAProtocolError) {
        ScriptedServer server([](ServerConnection& connection) {
            connection.Send("HTTP/1.1 200 OK\r\nContent-Length: 50\r\n\r\nshort");
            connection.Close();
        });

        const auto response = HttpClient::Send(server.Url(), Get(), Quick());

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Protocol);
    }

    // ---- the deadline and the cancel

    TEST(HttpClientTest, AServerThatStopsTalkingEndsWithTimeoutWithinTheOneDeadline) {
        ScriptedServer server(
            [](ServerConnection& connection) {
                connection.Send("HTTP/1.1 200 OK\r\nContent-Length: 50\r\n\r\nstart");
                connection.WaitForClose();
            },
            ScriptedServer::Options{.requireRequest = false});  // the deadline may pass before the client sends
        HttpClientSettings settings = Quick();
        settings.totalTimeout = kShortDeadline;
        const auto started = std::chrono::steady_clock::now();

        const auto response = HttpClient::Send(server.Url(), Get(), settings);

        const auto elapsed = std::chrono::steady_clock::now() - started;
        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Timeout);
        EXPECT_GE(elapsed, kShortDeadline / 2) << "it waited for the deadline, not less";
        EXPECT_LT(elapsed, kEndedEarlierThan);
        server.Finish();
        if (server.Accepted()) {
            EXPECT_TRUE(server.ClientClosed());
        }
    }

    TEST(HttpClientTest, ACancelFromAnotherThreadEndsTheWaitAndClosesTheStream) {
        std::atomic<bool> asked{false};
        ScriptedServer server([&asked](ServerConnection& connection) {
            asked = true;
            connection.WaitForClose();
        });
        std::atomic<bool> cancel{false};
        HttpClientSettings settings = Quick();
        settings.totalTimeout = kNeverTimeout;
        std::thread canceller([&] {
            WaitUntil([&] { return asked.load(); });
            cancel = true;
        });
        const auto started = std::chrono::steady_clock::now();

        const auto response = HttpClient::Send(server.Url(), Get(), settings, &cancel);

        const auto elapsed = std::chrono::steady_clock::now() - started;
        canceller.join();
        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Cancelled);
        EXPECT_LT(elapsed, kEndedEarlierThan);
        server.Finish();
        EXPECT_TRUE(server.ClientClosed());
    }

    TEST(HttpClientTest, AStreamThatFailsUnderACancelIsReportedAsCancelledNotAsTls) {
        std::atomic<bool> cancel{false};

        const auto response = SendOverBreakingStream(Quick(), [&cancel] { cancel = true; }, &cancel);

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Cancelled) << response.error().text;
    }

    TEST(HttpClientTest, AStreamThatFailsPastTheDeadlineIsReportedAsTimeoutNotAsTls) {
        HttpClientSettings settings = Quick();
        settings.totalTimeout = kShortDeadline;

        const auto response = SendOverBreakingStream(std::move(settings), [] { std::this_thread::sleep_for(kShortDeadline); });  // the stream spends the deadline

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Timeout) << response.error().text;
    }

    TEST(HttpClientTest, ACancelThatIsAlreadySetConnectsToNothing) {
        const std::atomic<bool> cancel{true};
        ScriptedServer server([](ServerConnection&) {}, ScriptedServer::Options{.readRequest = false});

        const auto response = HttpClient::Send(server.Url(), Get(), Quick(), &cancel);

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Cancelled);
    }

    TEST(HttpClientTest, ARefusedConnectionIsAConnectError) {
        HttpUrl url;
        url.host = "127.0.0.1";
        {
            auto listener = Socket::Listen(0);
            ASSERT_TRUE(listener.has_value());
            url.port = listener->GetLocalPort();
        }  // closed again: nothing listens on the port
        HttpClientRequest request = Get();
        request.bearerToken = kToken;

        const auto response = HttpClient::Send(url, request, Quick());

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Connect);
        ExpectNoToken(response.error());
    }

    // ---- the token

    TEST(HttpClientTest, ATokenIsNeverSentInClearTextAcrossANetwork) {
        const auto url = ParseHttpUrl("http://store.example/api/v1/entries");
        ASSERT_TRUE(url.has_value());
        HttpClientRequest request = Get();
        request.bearerToken = kToken;

        const auto response = HttpClient::Send(*url, request, Quick());

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Url);
        EXPECT_TRUE(StringView(response.error().text).starts_with("insecure_token"));
        ExpectNoToken(response.error());
    }

    TEST(HttpClientTest, ARequestThatIsNotValidIsRefusedBeforeAnyConnectWithoutTheToken) {
        const auto url = ParseHttpUrl("http://127.0.0.1:1/");
        ASSERT_TRUE(url.has_value());
        HttpClientRequest request = Get();
        request.bearerToken = kToken;
        request.headers.push_back({"X-Bad", "a\r\nInjected: 1"});

        const auto response = HttpClient::Send(*url, request, Quick());

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Url);
        ExpectNoToken(response.error());
    }

    // ---- https over the fake backend

    TEST(HttpClientTest, HttpsGoesThroughTheTlsBackendWithTheTokenAndTheName) {
        ScriptedServer server([](ServerConnection& connection) { connection.Send(Ok("secure")); }, ScriptedServer::Options{.tls = true});
        HttpClientRequest request = Get();
        request.bearerToken = kToken;

        const auto response = HttpClient::Send(server.Url("/api/v1/areas"), request, FakeTls());

        ASSERT_TRUE(response.has_value()) << response.error().text;
        EXPECT_EQ(response->body, "secure");
        EXPECT_EQ(server.Finish().Header("Authorization"), Format("Bearer {}", kToken));
    }

    TEST(HttpClientTest, ARejectedTlsHandshakeIsATlsError) {
        ScriptedServer server([](ServerConnection&) {}, ScriptedServer::Options{.tls = true, .rejectReason = "certificate expired"});
        HttpClientRequest request = Get();
        request.bearerToken = kToken;

        const auto response = HttpClient::Send(server.Url(), request, FakeTls());

        ASSERT_FALSE(response.has_value());
        EXPECT_EQ(response.error().kind, HttpClientErrorKind::Tls);
        EXPECT_NE(response.error().text.find("certificate expired"), String::npos) << response.error().text;
        ExpectNoToken(response.error());
    }

}  // namespace BECore::Tests
