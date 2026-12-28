#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <BECore/Threading/Thread.h>
#include <Common/AppFakeCurl.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Widgets/EditorLayout/AppUpdate/AppSession.h>
#include <Widgets/EditorLayout/AppUpdate/AppSignIn.h>
#include <gtest/gtest.h>

#if !defined(PLATFORM_WINDOWS)
#include <sys/stat.h>
#endif

namespace BECore::Tests {

    namespace {

        constexpr StringView kLatest = "https://builds.example.org/api/v1/apps/editor-mac/latest";
        constexpr StringView kOffer = "https://builds.example.org/editor-mac/";
        constexpr StringView kOrigin = "https://builds.example.org";

#if defined(PLATFORM_WINDOWS)
        constexpr bool kHasShell = false;
#else
        constexpr bool kHasShell = true;
#endif

        AppUpdateSite Site() {
            return AppUpdateSite{.origin = String(kOrigin.data(), kOrigin.size()), .page = "editor-mac"};
        }

        TEST(AppSignInSiteTest, OnlyTheSitesOwnAddressesHaveASite) {
            const Optional<AppUpdateSite> site = ParseUpdateSite(kLatest, kOffer);
            ASSERT_TRUE(site.has_value());
            EXPECT_EQ(site->origin, "https://builds.example.org");
            EXPECT_EQ(site->page, "editor-mac");
            EXPECT_TRUE(ParseUpdateSite("https://localhost:8443/api/v1/apps/a/latest", "https://localhost:8443/a/").has_value());

            const Pair<StringView, StringView> refused[] = {
                {"http://builds.example.org/api/v1/apps/editor-mac/latest", "http://builds.example.org/editor-mac/"},
                {"file:///tmp/latest.json", kOffer},
                {"https://builds.example.org/latest.json", kOffer},
                {"https://builds.example.org/api/v1/apps/editor-mac/latest?x=1", kOffer},
                {"https://builds.example.org/api/v1/apps/a/b/latest", "https://builds.example.org/a/b/"},
                {"https://builds.example.org/api/v1/apps/../latest", "https://builds.example.org/../"},
                {"https://builds.example.org/api/v1/apps/latest", "https://builds.example.org//"},
                {"https://someone@builds.example.org/api/v1/apps/editor-mac/latest", "https://someone@builds.example.org/editor-mac/"},
                {kLatest, "https://other.example.org/editor-mac/"},
                {kLatest, "https://builds.example.org.evil.example/editor-mac/"},
                {kLatest, "https://builds.example.org/editor-win/"},
                {kLatest, "https://builds.example.org/editor-mac"},
            };
            for (const auto& [address, offer] : refused) {
                EXPECT_FALSE(ParseUpdateSite(address, offer).has_value()) << address.data() << " " << offer.data();
            }
        }

        TEST(AppSignInPkceTest, TheChallengeIsTheOneOfRfc7636) {
            // Appendix B
            EXPECT_EQ(MakeSignInChallenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"), "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");

            const String verifier = MakeSignInVerifier();
            EXPECT_EQ(verifier.size(), 43u);
            EXPECT_NE(verifier, MakeSignInVerifier());
        }

        TEST(AppSignInAddressTest, StartAndClaimAskTheSiteOfTheRelease) {
            EXPECT_EQ(MakeSignInStartAddress(Site(), "CHALLENGE", 50123), "https://builds.example.org/auth/app/start?challenge=CHALLENGE&return=http://127.0.0.1:50123/signed-in");
            EXPECT_EQ(MakeSignInClaimAddress(Site(), "CODE", "VERIFIER"), "https://builds.example.org/auth/app/claim?code=CODE&verifier=VERIFIER");
        }

        TEST(AppSignInReturnTest, OnlyAReturnWithACodeIsRead) {
            EXPECT_EQ(ParseSignInReturn("GET /signed-in?code=eyJ9.a-b_c&host=evil.example HTTP/1.1").value_or(""), "eyJ9.a-b_c");
            EXPECT_EQ(ParseSignInReturn("GET /signed-in?host=h&code=abc HTTP/1.0").value_or(""), "abc");

            const StringView refused[] = {
                "POST /signed-in?code=abc HTTP/1.1",
                "GET /other?code=abc HTTP/1.1",
                "GET /signed-inX?code=abc HTTP/1.1",
                "GET /signed-in HTTP/1.1",
                "GET /signed-in?code= HTTP/1.1",
                "GET /signed-in?code=a&code=b HTTP/1.1",
                "GET /signed-in?code=a%22b HTTP/1.1",
                "GET /signed-in?code=a\"b HTTP/1.1",
                "GET /signed-in?xcode=abc HTTP/1.1",
                "GET /signed-in?code=abc",
                "",
            };
            for (const StringView line : refused) {
                EXPECT_FALSE(ParseSignInReturn(line).has_value()) << line.data();
            }
        }

        TEST(AppSignInCookieTest, TheSetCookiesAreKeptAsSentAndAClearingOneIsNot) {
            const StringView headers = "HTTP/1.1 200 Connection established\r\nSet-Cookie: proxy=1\r\n\r\n"
                                       "HTTP/2 303 \r\nlocation: /\r\nSet-Cookie: session=tok.sig; Path=/; Max-Age=2592000; HttpOnly\r\n"
                                       "set-cookie: state=; Path=/; Max-Age=0\r\nset-cookie: old=x; max-age=0\r\nSET-COOKIE: extra=2\r\n\r\n";
            EXPECT_EQ(ParseSignInCookies(headers), "session=tok.sig; extra=2");
            EXPECT_EQ(ParseSignInCookies("HTTP/2 303 \r\nlocation: /\r\n\r\n"), "");
        }

        TEST(AppSignInCurlTest, NeitherSecretIsOnTheCommandLine) {
            const CurlRequest request{.url = MakeSignInClaimAddress(Site(), "the-code", "the-verifier"), .cookie = "session=the-token", .configFile = Path("/tmp/private.curl")};
            for (const String& argument : MakeCurlArguments(request)) {
                for (const StringView secret : {StringView("the-code"), StringView("the-verifier"), StringView("the-token")}) {
                    EXPECT_EQ(StringView(argument).find(secret), StringView::npos) << argument.c_str();
                }
                EXPECT_NE(argument, "--location");
            }
            EXPECT_EQ(MakeCurlArguments(request)[1], "-q");

            EXPECT_EQ(MakeCurlConfig("https://a/b?c=d", "n=\"q\\v\"").value_or(""), "url = \"https://a/b?c=d\"\nheader = \"Cookie: n=\\\"q\\\\v\\\"\"\n");
            EXPECT_FALSE(MakeCurlConfig("https://a/\nurl = \"https://b/", "").has_value());
            EXPECT_FALSE(MakeCurlConfig("https://a/", "n=v\r\nX: y").has_value());
        }

        class AppSignInFileTest : public ::testing::Test {
        protected:
            TestTempFolder _folder{"app_sign_in"};
            std::atomic<bool> _cancel{false};

            Path SessionFile() const {
                return Path(_folder.PathOf("person")) / "session";
            }

            SignInClaim Claim(const String& program) const {
                return SignInClaim{.site = Site(), .code = "the-code", .verifier = "the-verifier", .sessionFile = SessionFile(), .program = program};
            }
        };

        TEST_F(AppSignInFileTest, ASessionGoesOnlyToItsOwnOriginAndOnlyFromAPrivateFile) {
            const Path file = SessionFile();
            EXPECT_FALSE(LoadAppSession(file, kOrigin).has_value());
            ASSERT_TRUE(SaveAppSession(file, kOrigin, "session=abc").has_value());

            EXPECT_EQ(LoadAppSession(file, kOrigin).value_or(""), "session=abc");
            EXPECT_FALSE(LoadAppSession(file, "https://other.example.org").has_value());
            EXPECT_FALSE(SaveAppSession(file, kOrigin, "a=b\nc=d").has_value());

#if !defined(PLATFORM_WINDOWS)
            ASSERT_EQ(::chmod(file.CStr(), 0644), 0);
            EXPECT_FALSE(LoadAppSession(file, kOrigin).has_value());
#endif
            RemoveAppSession(file);
            EXPECT_FALSE(GetFileInfo(file.View()).has_value());
        }

        TEST_F(AppSignInFileTest, AClaimKeepsTheCookieAndLeavesNoConfig) {
            if (!kHasShell) {
                GTEST_SKIP() << "no POSIX shell for the scripts";
            }
            const String curl = MakeFakeCurl(_folder, "printf 'HTTP/2 303 \\r\\nset-cookie: session=tok.sig; Path=/\\r\\n\\r\\n\\n303\\n'");

            const auto claimed = ClaimAppSession(Claim(curl), _cancel);

            ASSERT_TRUE(claimed.has_value()) << claimed.error().c_str();
            EXPECT_EQ(LoadAppSession(SessionFile(), kOrigin).value_or(""), "session=tok.sig");
            const auto config = ReadTextFile(_folder.PathOf("config"));
            ASSERT_TRUE(config.has_value());
            EXPECT_EQ(*config, "url = \"https://builds.example.org/auth/app/claim?code=the-code&verifier=the-verifier\"\n");
            const auto arguments = ReadTextFile(_folder.PathOf("arguments"));
            ASSERT_TRUE(arguments.has_value());
            EXPECT_EQ(StringView(*arguments).find("the-verifier"), StringView::npos);
            size_t files = 0;
            ASSERT_TRUE(WalkDirectory(SessionFile().Parent().View(), WalkMode::Folder, [&](StringView, FileKind) {
                            ++files;
                            return true;
                        }).has_value());
            EXPECT_EQ(files, 1u);
        }

        TEST_F(AppSignInFileTest, ARefusedClaimKeepsNothing) {
            if (!kHasShell) {
                GTEST_SKIP() << "no POSIX shell for the scripts";
            }
            const StringView answers[] = {
                "printf 'HTTP/2 403 \\r\\nset-cookie: session=x\\r\\n\\r\\n\\n403\\n'",
                "printf 'HTTP/2 303 \\r\\nlocation: /\\r\\n\\r\\n\\n303\\n'",
                "echo 'curl: (6) no such host' >&2; exit 6",
            };
            for (const StringView answer : answers) {
                EXPECT_FALSE(ClaimAppSession(Claim(MakeFakeCurl(_folder, answer)), _cancel).has_value()) << answer.data();
                EXPECT_FALSE(LoadAppSession(SessionFile(), kOrigin).has_value());
            }
        }

        TEST_F(AppSignInFileTest, ACancelledClaimDoesNotWaitForTheSite) {
            if (!kHasShell) {
                GTEST_SKIP() << "no POSIX shell for the scripts";
            }
            const String curl = MakeFakeCurl(_folder, "exec sleep 600");
            _cancel = true;

            const auto claimed = ClaimAppSession(Claim(curl), _cancel);

            ASSERT_FALSE(claimed.has_value());
            EXPECT_EQ(claimed.error(), "cancelled");
        }

#if BE_WITH_REMOTE_CONTROL

        /// Sends @p request to the listener as a browser does and gives all it answers
        String Visit(uint16_t port, StringView request) {
            auto socket = Socket::Connect(port);
            if (!socket || !socket->SendAll(AsBytes(request)) || !socket->SetReceiveTimeout(std::chrono::seconds(30))) {
                return {};
            }
            String answer;
            Array<uint8_t, 512> buffer;
            while (const auto received = socket->Receive(Span<uint8_t>(buffer.data(), buffer.size()))) {
                answer.append(reinterpret_cast<const char*>(buffer.data()), *received);
            }
            return answer;
        }

        class AppSignInListenerTest : public ::testing::Test {
        protected:
            std::atomic<bool> _cancel{false};
            std::expected<String, String> _code = std::unexpected(String("not waited"));

            Thread Wait(SignInListener& listener, std::chrono::milliseconds limit = std::chrono::seconds(60)) {
                return Thread("sign-in test", [this, &listener, limit] { _code = listener.WaitForCode(_cancel, limit); });
            }
        };

        TEST_F(AppSignInListenerTest, OtherRequestsAreAnswered404AndWaitedPast) {
            auto listener = SignInListener::Open();
            ASSERT_TRUE(listener.has_value()) << listener.error().c_str();
            Thread waiting = Wait(*listener);

            const String favicon = Visit(listener->GetPort(), "GET /favicon.ico HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
            const String done = Visit(listener->GetPort(), "GET /signed-in?code=abc.def&host=h HTTP/1.1\r\nHost: 127.0.0.1\r\nCookie: x=1\r\n\r\n");
            waiting.join();

            EXPECT_TRUE(StringView(favicon).starts_with("HTTP/1.1 404")) << favicon.c_str();
            EXPECT_TRUE(StringView(done).starts_with("HTTP/1.1 200")) << done.c_str();
            EXPECT_NE(StringView(done).find("close this tab"), StringView::npos);
            ASSERT_TRUE(_code.has_value()) << _code.error().c_str();
            EXPECT_EQ(*_code, "abc.def");
        }

        TEST_F(AppSignInListenerTest, ACancelEndsTheWait) {
            auto listener = SignInListener::Open();
            ASSERT_TRUE(listener.has_value());
            Thread waiting = Wait(*listener);
            _cancel = true;
            waiting.join();

            ASSERT_FALSE(_code.has_value());
            EXPECT_EQ(_code.error(), "cancelled");
        }

        TEST_F(AppSignInListenerTest, TheWaitHasALimit) {
            auto listener = SignInListener::Open();
            ASSERT_TRUE(listener.has_value());

            const auto code = listener->WaitForCode(_cancel, std::chrono::milliseconds(100));

            ASSERT_FALSE(code.has_value());
            EXPECT_NE(StringView(code.error()).find("in time"), StringView::npos) << code.error().c_str();
        }

#endif  // BE_WITH_REMOTE_CONTROL

    }  // namespace

}  // namespace BECore::Tests
