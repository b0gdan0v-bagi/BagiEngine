#include <Common/Printers.h>
#include <RemoteControl/HttpClientMessage.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kToken = "s3cret-token-value";
        constexpr size_t kBigLimit = 1024 * 1024;

        Span<const uint8_t> BytesOf(StringView text) {
            return Span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size());
        }

        /// What the reader makes of @p text fed in pieces of @p piece bytes (0: in one), then the end of the stream
        HttpResponseReader Read(StringView text, size_t maxBody = kBigLimit, size_t piece = 0) {
            HttpResponseReader reader(maxBody);
            if (piece == 0) {
                reader.Feed(BytesOf(text));
            } else {
                for (size_t at = 0; at < text.size(); at += piece) {
                    reader.Feed(BytesOf(text.substr(at, piece)));
                }
            }
            reader.Finish();
            return reader;
        }

        /// A request that passes
        HttpClientRequest GoodRequest() {
            HttpClientRequest request;
            request.host = "store.example";
            request.path = "/api/v1/entries?status=open";
            return request;
        }

        String Answer(StringView head, StringView body = {}) {
            return Format("HTTP/1.1 {}\r\n\r\n{}", head, body);
        }

        /// The head of `200 OK` with @p headers, each with its CR LF
        String Ok(StringView headers, StringView body = {}) {
            return Format("HTTP/1.1 200 OK\r\n{}\r\n{}", headers, body);
        }

        void ExpectFailure(const HttpResponseReader& reader, HttpResponseFault fault) {
            EXPECT_EQ(reader.GetState(), HttpResponseState::Failed);
            EXPECT_EQ(reader.GetFault(), fault);
            EXPECT_FALSE(reader.GetError().empty());
        }

    }  // namespace

    // ---- the request

    TEST(HttpClientMessageTest, AGetIsWrittenWithTheHeadersOfOneRequestPerConnection) {
        const auto bytes = BuildHttpRequest(GoodRequest());

        ASSERT_TRUE(bytes.has_value());
        EXPECT_EQ(*bytes, "GET /api/v1/entries?status=open HTTP/1.1\r\nHost: store.example\r\nUser-Agent: BagiEngine\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n");
    }

    TEST(HttpClientMessageTest, APostCarriesItsLengthAndTheBodyAfterTheHead) {
        HttpClientRequest request = GoodRequest();
        request.method = "POST";
        request.headers.push_back({"Content-Type", "application/json"});
        request.body = R"({"a":1})";

        const auto bytes = BuildHttpRequest(request);

        ASSERT_TRUE(bytes.has_value());
        EXPECT_NE(bytes->find("Content-Type: application/json\r\nContent-Length: 7\r\n\r\n{\"a\":1}"), String::npos);
    }

    TEST(HttpClientMessageTest, APostWithoutABodyHasALengthOfZero) {
        HttpClientRequest request = GoodRequest();
        request.method = "POST";

        const auto bytes = BuildHttpRequest(request);

        ASSERT_TRUE(bytes.has_value());
        EXPECT_NE(bytes->find("Content-Length: 0\r\n\r\n"), String::npos);
    }

    TEST(HttpClientMessageTest, TheTokenIsOnlyTheAuthorizationHeader) {
        HttpClientRequest request = GoodRequest();
        request.bearerToken = kToken;

        const auto bytes = BuildHttpRequest(request);

        ASSERT_TRUE(bytes.has_value());
        const String line = Format("\r\nAuthorization: Bearer {}\r\n", kToken);
        const size_t at = bytes->find(line.c_str());
        ASSERT_NE(at, String::npos);
        // The one place the token is: its own header
        EXPECT_EQ(bytes->find(kToken.data(), 0, kToken.size()), at + line.size() - kToken.size() - 2);
        EXPECT_EQ(bytes->find(kToken.data(), at + line.size(), kToken.size()), String::npos);
    }

    TEST(HttpClientMessageTest, AHeaderCannotCarryTheAuthorizationOrOtherLinesTheWriterOwns) {
        for (const StringView name : {"Authorization", "authorization", "HOST", "Content-Length", "Connection", "Accept-Encoding", "User-Agent", "Transfer-Encoding"}) {
            HttpClientRequest request = GoodRequest();
            request.headers.push_back({String(name.data(), name.size()), Format("Bearer {}", kToken)});

            const auto bytes = BuildHttpRequest(request);

            ASSERT_FALSE(bytes.has_value()) << name.data();
            EXPECT_EQ(bytes.error().find(kToken.data(), 0, kToken.size()), String::npos) << name.data();
        }
    }

    TEST(HttpClientMessageTest, AControlCharacterInATextIsRefusedAndTheErrorHoldsNoToken) {
        const Array<const char*, 4> bad = {"a\r\nX-Injected: 1", "a\nb", "a\rb", "a\0b"};
        for (const char* value : bad) {
            const String text = value == bad[3] ? String("a\0b", 3) : String(value);
            HttpClientRequest inHeader = GoodRequest();
            inHeader.bearerToken = kToken;
            inHeader.headers.push_back({"X-Note", text});
            HttpClientRequest inName = GoodRequest();
            inName.headers.push_back({text, "v"});
            HttpClientRequest inPath = GoodRequest();
            inPath.path = Format("/{}", text);
            HttpClientRequest inHost = GoodRequest();
            inHost.host = text;
            HttpClientRequest inToken = GoodRequest();
            inToken.bearerToken = Format("{}{}", kToken, text);

            for (const HttpClientRequest* request : {&inHeader, &inName, &inPath, &inHost, &inToken}) {
                const auto bytes = BuildHttpRequest(*request);
                ASSERT_FALSE(bytes.has_value());
                EXPECT_EQ(bytes.error().find(kToken.data(), 0, kToken.size()), String::npos);
            }
        }
    }

    TEST(HttpClientMessageTest, AMethodOtherThanGetOrPostAPathWithoutASlashAndABodyOfAGetAreRefused) {
        HttpClientRequest request = GoodRequest();
        request.method = "DELETE";
        EXPECT_FALSE(BuildHttpRequest(request).has_value());

        request = GoodRequest();
        request.method = "get";
        EXPECT_FALSE(BuildHttpRequest(request).has_value());

        request = GoodRequest();
        request.path = "api/v1";
        EXPECT_FALSE(BuildHttpRequest(request).has_value());

        request = GoodRequest();
        request.path = "/a b";
        EXPECT_FALSE(BuildHttpRequest(request).has_value());

        request = GoodRequest();
        request.body = "x";
        EXPECT_FALSE(BuildHttpRequest(request).has_value());

        request = GoodRequest();
        request.host = "";
        EXPECT_FALSE(BuildHttpRequest(request).has_value());
    }

    // ---- the answer: a body with a length

    TEST(HttpClientMessageTest, AnAnswerWithALengthIsDoneAsSoonAsTheBodyIsWhole) {
        const String text = Ok("ETag: \"v1\"\r\nContent-Type: application/json\r\nContent-Length: 5\r\n", "hello");
        HttpResponseReader reader(kBigLimit);

        EXPECT_EQ(reader.Feed(BytesOf(StringView(text).substr(0, text.size() - 1))), HttpResponseState::NeedMore);
        EXPECT_EQ(reader.Feed(BytesOf(StringView(text).substr(text.size() - 1))), HttpResponseState::Done);

        EXPECT_EQ(reader.GetResponse().status, 200);
        EXPECT_EQ(reader.GetResponse().etag, "\"v1\"");
        EXPECT_EQ(reader.GetResponse().contentType, "application/json");
        EXPECT_EQ(reader.GetResponse().body, "hello");
    }

    TEST(HttpClientMessageTest, TheSameBytesGiveTheSameAnswerWhateverThePieces) {
        const String text = Ok("Content-Length: 11\r\nETag: W/\"x\"\r\n", "hello world");
        const HttpResponseReader whole = Read(text);

        for (const size_t piece : {1u, 2u, 3u, 7u, 16u}) {
            const HttpResponseReader pieces = Read(text, kBigLimit, piece);
            ASSERT_EQ(pieces.GetState(), HttpResponseState::Done) << piece;
            EXPECT_EQ(pieces.GetResponse().body, whole.GetResponse().body);
            EXPECT_EQ(pieces.GetResponse().etag, whole.GetResponse().etag);
        }
    }

    TEST(HttpClientMessageTest, ARefusalWithABodyIsAnAnswerNotAnError) {
        const HttpResponseReader reader = Read(Answer("401 Unauthorized\r\nContent-Length: 21", R"({"detail":"no token"})"));

        ASSERT_EQ(reader.GetState(), HttpResponseState::Done);
        EXPECT_EQ(reader.GetResponse().status, 401);
        EXPECT_EQ(reader.GetResponse().body, R"({"detail":"no token"})");
    }

    TEST(HttpClientMessageTest, AnEmptyBodyOfLengthZeroIsDone) {
        const HttpResponseReader reader = Read(Ok("Content-Length: 0\r\n"));

        ASSERT_EQ(reader.GetState(), HttpResponseState::Done);
        EXPECT_TRUE(reader.GetResponse().body.empty());
    }

    TEST(HttpClientMessageTest, WhatFollowsADoneAnswerIsDropped) {
        HttpResponseReader reader(kBigLimit);
        reader.Feed(BytesOf(Ok("Content-Length: 2\r\n", "okHTTP/1.1 500 X\r\n\r\n")));

        EXPECT_EQ(reader.GetState(), HttpResponseState::Done);
        EXPECT_EQ(reader.GetResponse().status, 200);
        EXPECT_EQ(reader.GetResponse().body, "ok");
        EXPECT_EQ(reader.Finish(), HttpResponseState::Done);
    }

    TEST(HttpClientMessageTest, ALengthIsDigitsAndNothingElse) {
        for (const StringView length : {"+5", "-1", "5, 5", "0x5", "5.0", "", "five"}) {
            const HttpResponseReader reader = Read(Ok(Format("Content-Length: {}\r\n", length), "hello"));
            ExpectFailure(reader, HttpResponseFault::Protocol);
        }
    }

    TEST(HttpClientMessageTest, TwoDifferentLengthsAreRefusedAndTwoEqualOnesAreOne) {
        ExpectFailure(Read(Ok("Content-Length: 5\r\nContent-Length: 6\r\n", "hello!")), HttpResponseFault::Protocol);

        const HttpResponseReader same = Read(Ok("Content-Length: 5\r\ncontent-length: 5\r\n", "hello"));
        ASSERT_EQ(same.GetState(), HttpResponseState::Done);
        EXPECT_EQ(same.GetResponse().body, "hello");
    }

    TEST(HttpClientMessageTest, ALengthThatDoesNotFitANumberIsTooLarge) {
        ExpectFailure(Read(Ok("Content-Length: 99999999999999999999999999\r\n")), HttpResponseFault::TooLarge);
    }

    TEST(HttpClientMessageTest, ABodyOverTheLimitFailsWhenItIsAnnouncedBeforeItIsRead) {
        HttpResponseReader reader(10);

        EXPECT_EQ(reader.Feed(BytesOf(Ok("Content-Length: 11\r\n"))), HttpResponseState::Failed);

        EXPECT_EQ(reader.GetFault(), HttpResponseFault::TooLarge);
        EXPECT_TRUE(reader.GetResponse().body.empty());
    }

    TEST(HttpClientMessageTest, ABodyAtTheLimitIsTaken) {
        const HttpResponseReader reader = Read(Ok("Content-Length: 10\r\n", "0123456789"), 10);

        ASSERT_EQ(reader.GetState(), HttpResponseState::Done);
        EXPECT_EQ(reader.GetResponse().body.size(), 10u);
    }

    TEST(HttpClientMessageTest, ABodyCutShortIsAFailureAtTheEndOfTheStream) {
        ExpectFailure(Read(Ok("Content-Length: 10\r\n", "01234")), HttpResponseFault::Protocol);
    }

    // ---- the answer: chunked

    TEST(HttpClientMessageTest, AChunkedBodyIsJoinedWithItsExtensionsAndTrailersDropped) {
        const String text = Ok("Transfer-Encoding: chunked\r\nETag: \"c\"\r\n", "5;name=value\r\nhello\r\nA\r\n, world!!!\r\n0 ;last\r\nX-Trailer: 1\r\nX-Other: 2\r\n\r\n");

        for (const size_t piece : {0u, 1u, 2u, 5u}) {
            const HttpResponseReader reader = Read(text, kBigLimit, piece);
            ASSERT_EQ(reader.GetState(), HttpResponseState::Done) << piece;
            EXPECT_EQ(reader.GetResponse().body, "hello, world!!!") << piece;
            EXPECT_EQ(reader.GetResponse().etag, "\"c\"");
        }
    }

    TEST(HttpClientMessageTest, AChunkedBodyIsDoneWithoutTheEndOfTheStream) {
        HttpResponseReader reader(kBigLimit);

        EXPECT_EQ(reader.Feed(BytesOf(Ok("Transfer-Encoding: Chunked\r\n", "2\r\nhi\r\n0\r\n\r\n"))), HttpResponseState::Done);
    }

    TEST(HttpClientMessageTest, TheSumOfTheChunksIsUnderTheLimit) {
        ExpectFailure(Read(Ok("Transfer-Encoding: chunked\r\n", "4\r\nabcd\r\n4\r\nefgh\r\n0\r\n\r\n"), 7), HttpResponseFault::TooLarge);
        EXPECT_EQ(Read(Ok("Transfer-Encoding: chunked\r\n", "4\r\nabcd\r\n3\r\nefg\r\n0\r\n\r\n"), 7).GetState(), HttpResponseState::Done);
    }

    TEST(HttpClientMessageTest, AChunkOverTheLimitFailsBeforeItsBytesCome) {
        HttpResponseReader reader(8);

        EXPECT_EQ(reader.Feed(BytesOf(Ok("Transfer-Encoding: chunked\r\n", "9\r\n"))), HttpResponseState::Failed);
        EXPECT_EQ(reader.GetFault(), HttpResponseFault::TooLarge);
    }

    TEST(HttpClientMessageTest, AChunkSizeThatOverflowsIsTooLarge) {
        ExpectFailure(Read(Ok("Transfer-Encoding: chunked\r\n", "FFFFFFFFFFFFFFFFFFFF\r\n"), std::numeric_limits<size_t>::max()), HttpResponseFault::TooLarge);
    }

    TEST(HttpClientMessageTest, BadChunkFramingIsRefused) {
        for (const StringView body :
             {"zz\r\nab\r\n0\r\n\r\n", "\r\nab\r\n0\r\n\r\n", "2\r\nabXX0\r\n\r\n", "2\nab\r\n0\r\n\r\n", "2 x\r\nab\r\n0\r\n\r\n", "2\r\nab\r\n0\r\nT: a\x01\r\n\r\n", "-1\r\nab\r\n0\r\n\r\n"}) {
            ExpectFailure(Read(Ok("Transfer-Encoding: chunked\r\n", body)), HttpResponseFault::Protocol);
        }
    }

    TEST(HttpClientMessageTest, AChunkedBodyCutShortIsAFailure) {
        ExpectFailure(Read(Ok("Transfer-Encoding: chunked\r\n", "5\r\nhel")), HttpResponseFault::Protocol);
        ExpectFailure(Read(Ok("Transfer-Encoding: chunked\r\n", "5\r\nhello\r\n0\r\n")), HttpResponseFault::Protocol);
    }

    TEST(HttpClientMessageTest, ALongChunkLineAndLongTrailersAreRefused) {
        const String longExtension(kMaxHttpChunkLineBytes, 'x');
        ExpectFailure(Read(Ok("Transfer-Encoding: chunked\r\n", Format("1;{}\r\na\r\n0\r\n\r\n", longExtension))), HttpResponseFault::Protocol);

        String manyTrailers = "0\r\n";
        for (size_t i = 0; i <= kMaxHttpTrailerLines; ++i) {
            manyTrailers.append("T: v\r\n");
        }
        manyTrailers.append("\r\n");
        ExpectFailure(Read(Ok("Transfer-Encoding: chunked\r\n", manyTrailers)), HttpResponseFault::Protocol);

        String longTrailers = "0\r\n";
        const String line(kMaxHttpChunkLineBytes - 8, 'v');
        for (size_t at = 0; at <= kMaxHttpTrailerBytes; at += line.size()) {
            longTrailers.append("T: ");
            longTrailers.append(line);
            longTrailers.append("\r\n");
        }
        longTrailers.append("\r\n");
        ExpectFailure(Read(Ok("Transfer-Encoding: chunked\r\n", longTrailers)), HttpResponseFault::Protocol);
    }

    TEST(HttpClientMessageTest, ALengthWithAChunkedEncodingAndAnotherEncodingAreRefused) {
        ExpectFailure(Read(Ok("Transfer-Encoding: chunked\r\nContent-Length: 5\r\n", "5\r\nhello\r\n0\r\n\r\n")), HttpResponseFault::Protocol);
        ExpectFailure(Read(Ok("Transfer-Encoding: gzip, chunked\r\n", "0\r\n\r\n")), HttpResponseFault::Protocol);
        ExpectFailure(Read(Ok("Transfer-Encoding: chunked\r\nTransfer-Encoding: chunked\r\n", "0\r\n\r\n")), HttpResponseFault::Protocol);
    }

    // ---- the answer: no length

    TEST(HttpClientMessageTest, ABodyWithoutALengthEndsWithTheStream) {
        HttpResponseReader reader(kBigLimit);

        EXPECT_EQ(reader.Feed(BytesOf(Ok("", "until the close"))), HttpResponseState::NeedMore);
        EXPECT_EQ(reader.Finish(), HttpResponseState::Done);

        EXPECT_EQ(reader.GetResponse().body, "until the close");
    }

    TEST(HttpClientMessageTest, ABodyWithoutALengthIsHeldUnderTheLimit) {
        HttpResponseReader reader(5);

        EXPECT_EQ(reader.Feed(BytesOf(Ok("", "12345"))), HttpResponseState::NeedMore);
        EXPECT_EQ(reader.Feed(BytesOf("6")), HttpResponseState::Failed);
        EXPECT_EQ(reader.GetFault(), HttpResponseFault::TooLarge);
    }

    TEST(HttpClientMessageTest, AnythingElseThatTheStreamCutsIsAFailure) {
        ExpectFailure(Read(""), HttpResponseFault::Protocol);
        ExpectFailure(Read("HTTP/1.1 200 OK\r\nContent-Le"), HttpResponseFault::Protocol);
    }

    // ---- the answer: the head

    TEST(HttpClientMessageTest, AnAnswerOf204Or304HasNoBodyWhateverItsHeadersSay) {
        const HttpResponseReader noContent = Read(Answer("204 No Content\r\nContent-Length: 5\r\nTransfer-Encoding: gzip"));
        ASSERT_EQ(noContent.GetState(), HttpResponseState::Done);
        EXPECT_EQ(noContent.GetResponse().status, 204);
        EXPECT_TRUE(noContent.GetResponse().body.empty());

        HttpResponseReader notModified(kBigLimit);
        EXPECT_EQ(notModified.Feed(BytesOf(Answer("304 Not Modified\r\nETag: \"v9\"\r\nContent-Length: 100"))), HttpResponseState::Done);
        EXPECT_EQ(notModified.GetResponse().status, 304);
        EXPECT_EQ(notModified.GetResponse().etag, "\"v9\"");
    }

    TEST(HttpClientMessageTest, AnInterimAnswerIsSkipped) {
        const String text = Format("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 102 Processing\r\nX: y\r\n\r\n{}", Ok("Content-Length: 2\r\n", "ok"));

        for (const size_t piece : {0u, 1u, 4u}) {
            const HttpResponseReader reader = Read(text, kBigLimit, piece);
            ASSERT_EQ(reader.GetState(), HttpResponseState::Done) << piece;
            EXPECT_EQ(reader.GetResponse().status, 200);
            EXPECT_EQ(reader.GetResponse().body, "ok");
        }
    }

    TEST(HttpClientMessageTest, ALongRunOfInterimAnswersIsRefused) {
        String text;
        for (size_t i = 0; i <= kMaxInterimResponses; ++i) {
            text.append("HTTP/1.1 100 Continue\r\n\r\n");
        }
        ExpectFailure(Read(text), HttpResponseFault::Protocol);
    }

    TEST(HttpClientMessageTest, ARedirectIsNeverFollowedAndNamesItsStatus) {
        for (const int status : {300, 301, 302, 303, 307, 308}) {
            const HttpResponseReader reader = Read(Answer(Format("{} Moved\r\nLocation: http://other.example/\r\nContent-Length: 0", status)));
            ExpectFailure(reader, HttpResponseFault::Protocol);
            EXPECT_NE(reader.GetError().find(Format("{}", status).c_str()), String::npos);
            EXPECT_EQ(reader.GetError().find("other.example"), String::npos);
        }
    }

    TEST(HttpClientMessageTest, ABodyThatIsEncodedIsRefusedAndIdentityIsNot) {
        ExpectFailure(Read(Ok("Content-Encoding: gzip\r\nContent-Length: 2\r\n", "xx")), HttpResponseFault::Protocol);
        ExpectFailure(Read(Ok("Content-Encoding: br\r\n", "xx")), HttpResponseFault::Protocol);
        EXPECT_EQ(Read(Ok("Content-Encoding: Identity\r\nContent-Length: 2\r\n", "xx")).GetState(), HttpResponseState::Done);
    }

    TEST(HttpClientMessageTest, AStatusLineThatIsNotHttp1WithThreeDigitsIsRefused) {
        for (const StringView line : {"HTTP/2 200 OK", "HTTP/1.1 20 OK", "HTTP/1.1 2000 OK", "HTTP/1.1 600 X", "HTTP/1.1 099 X", "HTTP/1.1 abc X", "HTTP/1.2 200 OK", "HTTP/1.1  200 OK", "200 OK",
                                      "HTTP/1.1 200OK", "SSH-2.0-OpenSSH_9.0"}) {
            ExpectFailure(Read(Format("{}\r\nContent-Length: 0\r\n\r\n", line)), HttpResponseFault::Protocol);
        }
        EXPECT_EQ(Read("HTTP/1.0 200\r\nContent-Length: 0\r\n\r\n").GetState(), HttpResponseState::Done);
        EXPECT_EQ(Read("HTTP/1.1 503 \r\nContent-Length: 0\r\n\r\n").GetResponse().status, 503);
    }

    TEST(HttpClientMessageTest, ABadHeaderLineIsRefused) {
        for (const StringView line : {"NoColon", " Folded: value", "Bad Name: v", ": empty", "Name : v", "X: a\x01", "X: a\rb"}) {
            ExpectFailure(Read(Ok(Format("{}\r\n", line))), HttpResponseFault::Protocol);
        }
    }

    TEST(HttpClientMessageTest, AHeadWithTooManyHeadersOrTooLongIsRefused) {
        String many;
        for (size_t i = 0; i <= kMaxHttpResponseHeaders; ++i) {
            many.append(Format("X-{}: v\r\n", i));
        }
        ExpectFailure(Read(Ok(many)), HttpResponseFault::Protocol);

        String justEnough;
        for (size_t i = 0; i + 1 < kMaxHttpResponseHeaders; ++i) {
            justEnough.append(Format("X-{}: v\r\n", i));
        }
        EXPECT_EQ(Read(Ok(Format("{}Content-Length: 0\r\n", justEnough))).GetState(), HttpResponseState::Done);

        const String longValue(kMaxHttpResponseHeadBytes, 'v');
        ExpectFailure(Read(Ok(Format("X: {}\r\n", longValue))), HttpResponseFault::Protocol);
    }

    TEST(HttpClientMessageTest, AHeadThatNeverEndsFailsAtTheCapWithoutHoldingMore) {
        HttpResponseReader reader(kBigLimit);
        const String chunk(1024, 'a');
        reader.Feed(BytesOf("HTTP/1.1 200 OK\r\nX: "));

        for (size_t sent = 0; sent <= kMaxHttpResponseHeadBytes && reader.GetState() == HttpResponseState::NeedMore; sent += chunk.size()) {
            reader.Feed(BytesOf(chunk));
        }

        ExpectFailure(reader, HttpResponseFault::Protocol);
    }

    TEST(HttpClientMessageTest, AnErrorSentenceNeverRepeatsTheTextOfTheServer) {
        const HttpResponseReader reader = Read(Ok("X-Echo: s3cret\r\nContent-Encoding: s3cret\r\n"));

        ExpectFailure(reader, HttpResponseFault::Protocol);
        EXPECT_EQ(reader.GetError().find("s3cret"), String::npos);
    }

    TEST(HttpClientMessageTest, TheEmptyLineMayLieAcrossTwoFeedsAtAnySplit) {
        const String text = Ok("Content-Length: 1\r\n", "x");
        const size_t headEnd = text.find("\r\n\r\n");

        for (size_t split = headEnd; split <= headEnd + 4; ++split) {
            HttpResponseReader reader(kBigLimit);
            reader.Feed(BytesOf(StringView(text).substr(0, split)));
            reader.Feed(BytesOf(StringView(text).substr(split)));
            ASSERT_EQ(reader.GetState(), HttpResponseState::Done) << split;
            EXPECT_EQ(reader.GetResponse().body, "x");
        }
    }

}  // namespace BECore::Tests
