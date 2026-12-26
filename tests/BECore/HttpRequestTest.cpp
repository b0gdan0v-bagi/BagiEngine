#include <Common/Printers.h>
#include <Common/Require.h>
#include <RemoteControl/HttpRequest.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kToken = "0123456789abcdef";
        constexpr StringView kBody = R"({"jsonrpc":"2.0","id":1,"method":"ping"})";

        HttpLocalPolicy MakePolicy() {
            HttpLocalPolicy policy;
            policy.acceptsToken = [](StringView token) { return IsSameSecret(token, kToken); };
            return policy;
        }

        Span<const uint8_t> BytesOf(StringView text) {
            return Span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size());
        }

        /// A request that passes: @p headers are its header lines, each with its CR LF
        String Request(StringView requestLine, StringView headers, StringView body = {}) {
            return Format("{}\r\n{}\r\n{}", requestLine, headers, body);
        }

        String GoodHeaders(size_t length = kBody.size()) {
            return Format("Host: 127.0.0.1:8767\r\nAuthorization: Bearer {}\r\nContent-Length: {}\r\n", kToken, length);
        }

        String GoodRequest() {
            return Request("POST /mcp HTTP/1.1", GoodHeaders(), kBody);
        }

        /// What the reader of the page server makes of a request; the status is 0 when it is admitted
        HttpError PageVerdict(StringView requestLine, StringView headers = "Host: 127.0.0.1:8080\r\n") {
            const HttpLocalPolicy policy{.kind = HttpPolicyKind::Pages};
            HttpRequestReader reader(policy);
            const HttpReadState state = reader.Feed(BytesOf(Request(requestLine, headers)));
            if (state == HttpReadState::Refused) {
                return reader.GetError();
            }
            EXPECT_EQ(state, HttpReadState::Complete) << requestLine.data();
            return HttpError{.status = 0, .message = {}};
        }

        int PageRefusalOfHeaders(StringView headers) {
            return PageVerdict("GET /index.html HTTP/1.1", headers).status;
        }

        /// The status the reader refuses @p text with; 0 when it does not refuse it
        int RefusalOf(StringView text) {
            const HttpLocalPolicy policy = MakePolicy();
            HttpRequestReader reader(policy);
            return reader.Feed(BytesOf(text)) == HttpReadState::Refused ? reader.GetError().status : 0;
        }

        int RefusalOfHeaders(StringView headers) {
            return RefusalOf(Request("POST /mcp HTTP/1.1", headers, kBody));
        }

        int RefusalWithExtraHeader(StringView line) {
            return RefusalOfHeaders(Format("{}{}\r\n", GoodHeaders(), line));
        }

    }  // namespace

    TEST(HttpRequestTest, AGoodRequestIsRead) {
        const HttpLocalPolicy policy = MakePolicy();
        HttpRequestReader reader(policy);

        ASSERT_EQ(reader.Feed(BytesOf(GoodRequest())), HttpReadState::Complete);

        const HttpRequest& request = reader.GetRequest();
        EXPECT_EQ(request.method, "POST");
        EXPECT_EQ(request.target, "/mcp");
        EXPECT_EQ(Require(request.FindHeader("host")), "127.0.0.1:8767");
        EXPECT_EQ(GetBearerToken(request), kToken);
        EXPECT_EQ(StringView(request.body), kBody);
    }

    TEST(HttpRequestTest, ARequestSplitAtAnyByteIsTheSameRequest) {
        const HttpLocalPolicy policy = MakePolicy();
        const String text = GoodRequest();
        for (size_t split = 0; split <= text.size(); ++split) {
            HttpRequestReader reader(policy);
            reader.Feed(BytesOf(StringView(text).substr(0, split)));
            EXPECT_EQ(reader.GetState(), split == text.size() ? HttpReadState::Complete : HttpReadState::NeedMore) << split;
            reader.Feed(BytesOf(StringView(text).substr(split)));
            ASSERT_EQ(reader.GetState(), HttpReadState::Complete) << split;
            EXPECT_EQ(StringView(reader.GetRequest().body), kBody) << split;
        }

        HttpRequestReader byByte(policy);
        for (size_t i = 0; i < text.size(); ++i) {
            byByte.Feed(BytesOf(StringView(text).substr(i, 1)));
        }
        ASSERT_EQ(byByte.GetState(), HttpReadState::Complete);
        EXPECT_EQ(StringView(byByte.GetRequest().body), kBody);
    }

    TEST(HttpRequestTest, BytesBeyondTheLengthAreNotPartOfTheRequest) {
        const HttpLocalPolicy policy = MakePolicy();
        HttpRequestReader reader(policy);

        ASSERT_EQ(reader.Feed(BytesOf(Format("{}{}", GoodRequest(), GoodRequest()))), HttpReadState::Complete);
        reader.Feed(BytesOf(GoodRequest()));

        EXPECT_EQ(StringView(reader.GetRequest().body), kBody);
    }

    TEST(HttpRequestTest, ARefusedHeadIsAnsweredBeforeItsBody) {
        const HttpLocalPolicy policy = MakePolicy();
        HttpRequestReader reader(policy);

        const String head = Format("POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: {}\r\n\r\n", kBody.size());

        EXPECT_EQ(reader.Feed(BytesOf(head)), HttpReadState::Refused);
        EXPECT_EQ(reader.GetError().status, HttpStatus::kUnauthorized);
    }

    TEST(HttpRequestTest, OnlyAHostOfThisMachineIsServed) {
        const String tail = Format("Authorization: Bearer {}\r\nContent-Length: {}\r\n", kToken, kBody.size());

        EXPECT_EQ(RefusalOfHeaders(Format("Host: localhost\r\n{}", tail)), 0);
        EXPECT_EQ(RefusalOfHeaders(Format("Host: [::1]:8767\r\n{}", tail)), 0);
        EXPECT_EQ(RefusalOfHeaders(tail), HttpStatus::kBadRequest);
        for (const StringView host : {"evil.example", "evil.example:8767", "127.0.0.1.evil.example", "localhost.", "localhost@evil.example", "192.168.0.2", "0.0.0.0", ""}) {
            EXPECT_EQ(RefusalOfHeaders(Format("Host: {}\r\n{}", host, tail)), HttpStatus::kForbidden) << host.data();
        }
    }

    TEST(HttpRequestTest, ARefusalOfAHostThatHoldsTheTokenDoesNotRepeatIt) {
        const HttpLocalPolicy policy = MakePolicy();
        HttpRequestReader reader(policy);

        ASSERT_EQ(reader.Feed(BytesOf(Format("POST /mcp HTTP/1.1\r\nHost: localhozation: Bearer {}\r\n\r\n", kToken))), HttpReadState::Refused);

        EXPECT_EQ(reader.GetError().message.find(kToken.data(), 0, kToken.size()), String::npos) << reader.GetError().message.c_str();
    }

    TEST(HttpRequestTest, AnyOriginIsRefused) {
        for (const StringView origin : {"https://evil.example", "http://127.0.0.1:8767", "http://localhost", "null", ""}) {
            EXPECT_EQ(RefusalWithExtraHeader(Format("Origin: {}", origin)), HttpStatus::kForbidden) << origin.data();
            EXPECT_EQ(RefusalWithExtraHeader(Format("oRiGiN:{}", origin)), HttpStatus::kForbidden) << origin.data();
        }
    }

    TEST(HttpRequestTest, ATokenIsRequired) {
        const auto refusal = [](StringView authorization) { return RefusalOfHeaders(Format("Host: 127.0.0.1\r\n{}Content-Length: {}\r\n", authorization, kBody.size())); };

        EXPECT_EQ(refusal(Format("Authorization: bearer  {} \r\n", kToken)), 0);
        EXPECT_EQ(refusal(""), HttpStatus::kUnauthorized);
        EXPECT_EQ(refusal("Authorization: Bearer\r\n"), HttpStatus::kUnauthorized);
        EXPECT_EQ(refusal("Authorization: Bearer 0123456789abcdeF\r\n"), HttpStatus::kUnauthorized);
        EXPECT_EQ(refusal(Format("Authorization: Bearer {}0\r\n", kToken)), HttpStatus::kUnauthorized);
        EXPECT_EQ(refusal(Format("Authorization: Bearer {}\r\n", kToken.substr(1))), HttpStatus::kUnauthorized);
        EXPECT_EQ(refusal(Format("Authorization: Basic {}\r\n", kToken)), HttpStatus::kUnauthorized);
        EXPECT_EQ(refusal(Format("Authorization: {}\r\n", kToken)), HttpStatus::kUnauthorized);
        EXPECT_EQ(refusal(Format("X-Token: {}\r\n", kToken)), HttpStatus::kUnauthorized);
    }

    TEST(HttpRequestTest, APolicyWithoutATokenAdmitsNobody) {
        EXPECT_FALSE(IsSameSecret("", ""));

        const HttpLocalPolicy policy{};
        HttpRequestReader reader(policy);
        EXPECT_EQ(reader.Feed(BytesOf(GoodRequest())), HttpReadState::Refused);
        EXPECT_EQ(reader.GetError().status, HttpStatus::kUnauthorized);
    }

    TEST(HttpRequestTest, OnlyAPostOfThePathIsServed) {
        for (const StringView target : {"/", "/mcp/", "/mcp?token=1", "/MCP", "http://127.0.0.1/mcp"}) {
            EXPECT_EQ(RefusalOf(Request(Format("POST {} HTTP/1.1", target), GoodHeaders(), kBody)), HttpStatus::kNotFound) << target.data();
        }
        for (const StringView method : {"GET", "DELETE", "OPTIONS", "PUT", "post"}) {
            EXPECT_EQ(RefusalOf(Request(Format("{} /mcp HTTP/1.1", method), GoodHeaders(), kBody)), HttpStatus::kMethodNotAllowed) << method.data();
        }
    }

    TEST(HttpRequestTest, AStrangerLearnsNothingButThatItIsRefused) {
        // A wrong path and method of a request without a token answer as a good one does
        EXPECT_EQ(RefusalOf("GET /other HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"), HttpStatus::kUnauthorized);
        EXPECT_EQ(RefusalOf("GET /other HTTP/1.1\r\nHost: evil.example\r\n\r\n"), HttpStatus::kForbidden);
    }

    TEST(HttpRequestTest, TheLengthOfTheBodyIsOneContentLength) {
        const String head = Format("Host: 127.0.0.1\r\nAuthorization: Bearer {}\r\n", kToken);
        const auto refusal = [&head](StringView lines) { return RefusalOfHeaders(Format("{}{}", head, lines)); };

        EXPECT_EQ(refusal(""), HttpStatus::kLengthRequired);
        EXPECT_EQ(refusal("Content-Length: 2\r\nContent-Length: 2\r\n"), HttpStatus::kBadRequest);
        EXPECT_EQ(refusal("Content-Length: 2\r\ncontent-length: 40\r\n"), HttpStatus::kBadRequest);
        for (const StringView value : {"", "2, 2", "-1", "+2", "0x10", "2 2", "two"}) {
            EXPECT_EQ(refusal(Format("Content-Length: {}\r\n", value)), HttpStatus::kBadRequest) << value.data();
        }
        EXPECT_EQ(refusal("Transfer-Encoding: chunked\r\n"), HttpStatus::kNotImplemented);
        EXPECT_EQ(refusal("Content-Length: 2\r\nTransfer-Encoding: identity\r\n"), HttpStatus::kNotImplemented);
        EXPECT_EQ(refusal(Format("Content-Length: {}\r\n", kMaxHttpBodyBytes + 1)), HttpStatus::kContentTooLarge);
        EXPECT_EQ(refusal("Content-Length: 99999999999999999999999999\r\n"), HttpStatus::kContentTooLarge);

        const HttpLocalPolicy policy = MakePolicy();
        HttpRequestReader longest(policy);
        EXPECT_EQ(longest.Feed(BytesOf(Format("POST /mcp HTTP/1.1\r\n{}Content-Length: {}\r\n\r\n", head, kMaxHttpBodyBytes))), HttpReadState::NeedMore);
    }

    TEST(HttpRequestTest, AHeadOverTheLimitIsRefused) {
        const HttpLocalPolicy policy = MakePolicy();
        const String endless(kMaxHttpHeadBytes, 'a');

        HttpRequestReader reader(policy);
        EXPECT_EQ(reader.Feed(BytesOf(StringView(endless).substr(1))), HttpReadState::NeedMore);
        EXPECT_EQ(reader.Feed(BytesOf("a")), HttpReadState::Refused);
        EXPECT_EQ(reader.GetError().status, HttpStatus::kHeadersTooLarge);

        // A head that is whole but long is refused too, and one of the limit is not
        const String base = Format("POST /mcp HTTP/1.1\r\n{}X-Fill: ", GoodHeaders());
        const size_t fill = kMaxHttpHeadBytes - base.size() - StringView("\r\n\r\n").size();
        EXPECT_EQ(RefusalOf(Format("{}{}\r\n\r\n{}", base, String(fill, 'x'), kBody)), 0);
        EXPECT_EQ(RefusalOf(Format("{}{}\r\n\r\n{}", base, String(fill + 1, 'x'), kBody)), HttpStatus::kHeadersTooLarge);
    }

    TEST(HttpRequestTest, AHeadThatTwoReadersCouldReadDifferentlyIsRefused) {
        for (const StringView line : {"Content-Length : 2", " folded", "\tfolded", "no colon", ": empty", "Na me: x", "X: a\nOrigin: y", "X: a\rb", "X: a\x01", "Host: evil.example",
                                      "Authorization: Bearer x", "Content-Type: a\r\nContent-Type: b"}) {
            EXPECT_EQ(RefusalWithExtraHeader(line), HttpStatus::kBadRequest) << line.data();
        }
        EXPECT_EQ(RefusalWithExtraHeader(StringView("X: a\0b", 6)), HttpStatus::kBadRequest);

        for (const StringView requestLine : {"POST /mcp HTTP/1.0", "POST /mcp HTTP/2", "POST /mcp", "POST  /mcp HTTP/1.1", "POST /mcp HTTP/1.1 ", "POST /m cp HTTP/1.1", " POST /mcp HTTP/1.1", ""}) {
            EXPECT_EQ(RefusalOf(Request(requestLine, GoodHeaders(), kBody)), HttpStatus::kBadRequest) << requestLine.data();
        }
    }

    TEST(HttpRequestTest, AnAnswerSaysItsLengthAndClosesTheConnection) {
        HttpResponse response;
        response.headers.push_back({"Content-Type", "application/json"});
        response.headers.push_back({"X-Injected", "a\r\nSet-Cookie: b"});
        response.body = "{}";

        EXPECT_EQ(BuildHttpResponse(response), "HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Length: 2\r\nContent-Type: application/json\r\n\r\n{}");

        const String unauthorized = BuildHttpResponse(MakeErrorResponse({HttpStatus::kUnauthorized, "no"}));
        EXPECT_TRUE(StringView(unauthorized).starts_with("HTTP/1.1 401 Unauthorized\r\n"));
        EXPECT_NE(unauthorized.find("\r\nWWW-Authenticate: Bearer\r\n"), String::npos);
        EXPECT_NE(BuildHttpResponse(MakeErrorResponse({HttpStatus::kMethodNotAllowed, "no"})).find("\r\nAllow: POST\r\n"), String::npos);
    }

    TEST(HttpRequestTest, ABrowserAsksThePagesWithNoTokenAndNoLength) {
        EXPECT_EQ(PageVerdict("GET /index.html HTTP/1.1").status, 0);
        EXPECT_EQ(PageVerdict("HEAD /app.wasm HTTP/1.1").status, 0);
        EXPECT_EQ(PageRefusalOfHeaders("Host: localhost\r\nOrigin: http://localhost:8080\r\nContent-Length: 0\r\n"), 0);
    }

    TEST(HttpRequestTest, ThePagesAreForThisMachineAlone) {
        EXPECT_EQ(PageRefusalOfHeaders(""), HttpStatus::kBadRequest);
        EXPECT_EQ(PageRefusalOfHeaders("Host: evil.example\r\n"), HttpStatus::kForbidden);
        for (const StringView origin : {"https://evil.example", "http://127.0.0.1.evil.example", "null", ""}) {
            EXPECT_EQ(PageRefusalOfHeaders(Format("Host: 127.0.0.1\r\nOrigin: {}\r\n", origin)), HttpStatus::kForbidden) << origin.data();
        }
    }

    TEST(HttpRequestTest, ThePagesAreOnlyRead) {
        const HttpError posted = PageVerdict("POST /index.html HTTP/1.1");
        EXPECT_EQ(posted.status, HttpStatus::kMethodNotAllowed);
        EXPECT_NE(BuildHttpResponse(MakeErrorResponse(posted)).find("\r\nAllow: GET, HEAD\r\n"), String::npos);
        EXPECT_EQ(PageRefusalOfHeaders("Host: 127.0.0.1\r\nContent-Length: 1\r\n"), HttpStatus::kContentTooLarge);
    }

}  // namespace BECore::Tests
