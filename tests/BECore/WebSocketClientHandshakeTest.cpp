#include <Common/Printers.h>
#include <RemoteControl/WebSocketClientHandshake.h>
#include <RemoteControl/WebSocketHandshake.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kRfcKey = "dGhlIHNhbXBsZSBub25jZQ==";
        constexpr const char* kRfcAccept = "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=";

        /// A server answer that passes until a test changes it
        class Response {
        public:
            String statusLine = "HTTP/1.1 101 Switching Protocols";
            Vector<String> headers = {"Upgrade: websocket", "Connection: Upgrade", Format("Sec-WebSocket-Accept: {}", kRfcAccept)};

            Response& Add(StringView line) {
                headers.emplace_back(line);
                return *this;
            }

            Response& Remove(StringView name) {
                eastl::erase_if(headers, [&](const String& line) { return StringView(line).starts_with(name); });
                return *this;
            }

            [[nodiscard]] String Text() const {
                String text = Format("{}\r\n", statusLine);
                for (const String& line : headers) {
                    AppendFormat(text, "{}\r\n", line);
                }
                text += "\r\n";
                return text;
            }

            [[nodiscard]] std::expected<void, String> Check() const {
                const String text = Text();
                return CheckServerHandshakeResponse(text, kRfcKey);
            }
        };

        void ExpectRefused(const Response& response, StringView messagePart) {
            const auto result = response.Check();
            if (result.has_value()) {
                ADD_FAILURE() << "accepted: " << response.Text();
                return;
            }
            EXPECT_NE(StringView(result.error().c_str()).find(messagePart), StringView::npos) << result.error().c_str();
        }

        WebSocketUrl Url(StringView text) {
            auto url = ParseWebSocketUrl(text);
            EXPECT_TRUE(url.has_value());
            return url ? *url : WebSocketUrl{};
        }

    }  // namespace

    TEST(WebSocketClientHandshakeTest, RequestTextByteForByte) {
        const String request = BuildClientHandshakeRequest(Url("ws://example.com:8080/rooms?x=1"), kRfcKey);
        EXPECT_EQ(request, "GET /rooms?x=1 HTTP/1.1\r\n"
                           "Host: example.com:8080\r\n"
                           "Upgrade: websocket\r\n"
                           "Connection: Upgrade\r\n"
                           "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                           "Sec-WebSocket-Version: 13\r\n"
                           "\r\n");
    }

    TEST(WebSocketClientHandshakeTest, RequestHasAnOriginOnlyWhenOneIsGiven) {
        const WebSocketUrl url = Url("wss://example.com");
        EXPECT_EQ(BuildClientHandshakeRequest(url, kRfcKey).find("Origin"), String::npos);
        const String withOrigin = BuildClientHandshakeRequest(url, kRfcKey, "https://game.example.com");
        EXPECT_EQ(withOrigin, "GET / HTTP/1.1\r\n"
                              "Host: example.com\r\n"
                              "Upgrade: websocket\r\n"
                              "Connection: Upgrade\r\n"
                              "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                              "Sec-WebSocket-Version: 13\r\n"
                              "Origin: https://game.example.com\r\n"
                              "\r\n");
    }

    TEST(WebSocketClientHandshakeTest, TheServerParserAcceptsTheRequestOfTheClient) {
        HandshakePolicy policy;
        policy.loopbackOnly = false;
        const String request = BuildClientHandshakeRequest(Url("ws://example.com/x"), kRfcKey);
        const auto key = ParseHandshakeRequest(StringView(request.data(), request.size() - 2), policy);  // the head ends with the empty line, which the reader drops
        ASSERT_TRUE(key.has_value()) << key.error().message.c_str();
        EXPECT_EQ(*key, kRfcKey);
    }

    TEST(WebSocketClientHandshakeTest, ClientKeyIs16BytesInBase64AndDiffersBetweenDraws) {
        std::random_device random;
        const String first = GenerateClientKey(random);
        const String second = GenerateClientKey(random);
        EXPECT_EQ(first.size(), 24u);
        EXPECT_TRUE(first.substr(22) == "==");
        EXPECT_NE(first, second);
        // The server's own check of the shape accepts it
        const String request = BuildClientHandshakeRequest(Url("ws://a.com"), first);
        EXPECT_TRUE(ParseHandshakeRequest(StringView(request.data(), request.size() - 2), HandshakePolicy{.loopbackOnly = false}).has_value());
    }

    TEST(WebSocketClientHandshakeTest, TheAnswerOfRfc6455Passes) {
        const Response response;
        const auto result = response.Check();
        EXPECT_TRUE(result.has_value()) << result.error().c_str();
    }

    TEST(WebSocketClientHandshakeTest, TheServersOwnAnswerPasses) {
        const String answer = BuildAcceptResponse(kRfcKey);
        const auto result = CheckServerHandshakeResponse(StringView(answer), kRfcKey);
        EXPECT_TRUE(result.has_value()) << result.error().c_str();
    }

    TEST(WebSocketClientHandshakeTest, HeaderNamesAndTheConnectionTokenListAreRead) {
        Response response;
        response.headers = {"UPGRADE: WebSocket", "connection: keep-alive, Upgrade", Format("sec-websocket-accept:  {}  ", kRfcAccept)};
        const auto result = response.Check();
        EXPECT_TRUE(result.has_value()) << result.error().c_str();
    }

    TEST(WebSocketClientHandshakeTest, AnswerWithoutTheTrailingEmptyLineIsRead) {
        const String text = Format("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: {}", kRfcAccept);
        EXPECT_TRUE(CheckServerHandshakeResponse(text, kRfcKey).has_value());
    }

    TEST(WebSocketClientHandshakeTest, EachCheckFailsOnItsOwn) {
        {
            Response response;
            response.statusLine = "HTTP/1.1 403 Forbidden";
            ExpectRefused(response, "403");
        }
        {
            Response response;
            response.statusLine = "HTTP/1.1 200 OK";
            ExpectRefused(response, "200");
        }
        {
            Response response;
            response.statusLine = "HTTP/1.0 101 Switching Protocols";
            ExpectRefused(response, "not an HTTP/1.1");
        }
        {
            Response response;
            response.statusLine = "garbage";
            ExpectRefused(response, "not an HTTP/1.1");
        }
        {
            Response response;
            response.statusLine = "HTTP/1.1 1011 x";
            ExpectRefused(response, "not an HTTP/1.1");
        }
        {
            Response response;
            response.Remove("Upgrade");
            ExpectRefused(response, "Upgrade");
        }
        {
            Response response;
            response.Remove("Upgrade").Add("Upgrade: h2c");
            ExpectRefused(response, "Upgrade");
        }
        {
            Response response;
            response.Remove("Connection");
            ExpectRefused(response, "Connection");
        }
        {
            Response response;
            response.Remove("Connection").Add("Connection: close");
            ExpectRefused(response, "Connection");
        }
        {
            Response response;
            response.Remove("Sec-WebSocket-Accept").Add("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOp=");
            ExpectRefused(response, "does not match");
        }
        {
            Response response;
            response.Remove("Sec-WebSocket-Accept").Add("Sec-WebSocket-Accept: S3PPLMBITXAQ9KYGZZHZRBK+XOO=");  // the right letters in the wrong case
            ExpectRefused(response, "does not match");
        }
        {
            Response response;
            response.Remove("Sec-WebSocket-Accept");
            ExpectRefused(response, "lacks 'Sec-WebSocket-Accept'");
        }
        {
            Response response;
            response.Add(Format("Sec-WebSocket-Accept: {}", kRfcAccept));
            ExpectRefused(response, "repeats");
        }
    }

    TEST(WebSocketClientHandshakeTest, AnExtensionOrSubProtocolTheRequestDidNotAskForIsRefused) {
        {
            Response response;
            response.Add("Sec-WebSocket-Extensions: permessage-deflate");
            ExpectRefused(response, "sec-websocket-extensions");
        }
        {
            Response response;
            response.Add("Sec-WebSocket-Protocol: chat");
            ExpectRefused(response, "sec-websocket-protocol");
        }
    }

    TEST(WebSocketClientHandshakeTest, MalformedHeaderLineAndEmptyAnswerAreRefused) {
        Response response;
        response.Add("no colon here");
        ExpectRefused(response, "no name or no colon");
        const auto empty = CheckServerHandshakeResponse("", kRfcKey);
        ASSERT_FALSE(empty.has_value());
    }

    TEST(WebSocketClientHandshakeTest, AHeadThatTwoReadersCouldReadDifferentlyIsRefused) {
        const auto refused = [](StringView line, StringView messagePart) {
            Response response;
            response.Add(line);
            ExpectRefused(response, messagePart);
        };
        refused("Host : a", "no name or no colon");
        refused("Origin : x", "no name or no colon");
        refused(" folded", "no name or no colon");
        refused("X-A: a\x01", "control character");
        refused("\nX-A: a", "after its empty line");
        refused("\r\nX-A: a", "after its empty line");
    }

    TEST(WebSocketClientHandshakeTest, AHeadOverTheLimitIsRefused) {
        Response response;
        response.Add(Format("X-Padding: {}", String(kMaxHandshakeBytes, 'a')));
        ExpectRefused(response, "too long");
    }

    TEST(WebSocketClientHandshakeTest, ARefusalRepeatsTheStatusLineCutAndAsPrintableText) {
        Response response;
        response.statusLine = Format("HTTP/1.1 503 {}\x1B[2J\x01", String(500, 'x'));
        const auto result = response.Check();
        ASSERT_FALSE(result.has_value());
        EXPECT_NE(result.error().find("HTTP/1.1 503"), String::npos);
        EXPECT_LT(result.error().size(), 200u) << "the line of a hostile server is not echoed whole";

        Response escapes;
        escapes.statusLine = "HTTP/1.1 404 \x1B[31mred\x07";
        const auto escaped = escapes.Check();
        ASSERT_FALSE(escaped.has_value());
        for (const char letter : escaped.error()) {
            EXPECT_TRUE(letter >= ' ' && letter <= '~') << "a control character of the server's line reached the log";
        }
    }

    /// The perf set reads the line it prints (`.claude/rules/perf-project.md`, `websocket-handshake-scans`)
    TEST(WebSocketClientHandshakeCostTest, DISABLED_FullHeadsOfRepeatedTokens) {
        double worst = 0.0;
        for (const String line : {String("Upgrade: a\r\n"), String("Connection: ,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,,\r\n"), String("a:\r\n")}) {
            Response response;
            String head = response.Text();
            head.erase(head.size() - 2);
            while (head.size() + line.size() + 2 <= kMaxHandshakeBytes) {
                head += line;
            }
            head += "\r\n";
            const auto begin = std::chrono::steady_clock::now();
            (void)CheckServerHandshakeResponse(head, kRfcKey);
            worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
        }
        std::printf("HandshakeCost client_scan_ms=%.3f\n", worst);
    }

}  // namespace BECore::Tests
