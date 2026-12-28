#include <BECore/File/File.h>
#include <BECore/Threading/Thread.h>
#include <Common/AppFakeCurl.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>
#include <Widgets/EditorLayout/AppUpdate/AppDownload.h>
#include <Widgets/EditorLayout/AppUpdate/AppSession.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kOrigin = "https://builds.example.org";
        constexpr uint64_t kBuild = 42;
        /// sha256 of the text `payload`
        constexpr StringView kPayloadDigest = "239f59ed55e737c77147cf55ad0c1b030b6d7ee748a7426952f9b852d5a935e5";

#if defined(PLATFORM_MACOS)
        constexpr bool kHasMacTools = true;
#else
        constexpr bool kHasMacTools = false;
#endif

        AppUpdateSite Site() {
            return AppUpdateSite{.origin = String(kOrigin.data(), kOrigin.size()), .page = "editor-mac"};
        }

        CurlAnswer Answer(int status, StringView headers = {}) {
            return CurlAnswer{.httpStatus = status, .headers = String(headers.data(), headers.size())};
        }

        TEST(AppDownloadAnswerTest, TheFileIsTheBuildOnThePageOfTheOffer) {
            EXPECT_EQ(MakeDownloadAddress(Site(), kBuild), "https://builds.example.org/editor-mac/42.zip");
        }

        TEST(AppDownloadAnswerTest, EachStatusHasItsOutcome) {
            const Pair<int, AppDownloadError> statuses[] = {
                {401, AppDownloadError::SignInAgain}, {403, AppDownloadError::NoAccess}, {404, AppDownloadError::NotFound},
                {303, AppDownloadError::Failed},      {500, AppDownloadError::Failed},   {0, AppDownloadError::Failed},
            };
            for (const auto& [status, reason] : statuses) {
                const auto digest = ReadDownloadAnswer(Answer(status));
                ASSERT_FALSE(digest.has_value()) << status;
                EXPECT_EQ(digest.error().reason, reason) << status;
            }

            CurlAnswer cut = Answer(200, Format("HTTP/2 200 \r\nX-Content-Sha256: {}\r\n\r\n", kPayloadDigest));
            cut.exitCode = 18;
            EXPECT_FALSE(ReadDownloadAnswer(cut).has_value());
        }

        TEST(AppDownloadAnswerTest, TheDigestIsTheOneOfTheResponseItself) {
            const String headers = Format("HTTP/1.1 200 Connection established\r\nX-Content-Sha256: {}\r\n\r\n"
                                          "HTTP/2 200 \r\ncontent-type: application/zip\r\nX-CONTENT-SHA256: {} \r\n\r\n",
                                          String(64, '0'), kPayloadDigest);
            const auto digest = ReadDownloadAnswer(Answer(200, headers));
            ASSERT_TRUE(digest.has_value());
            EXPECT_EQ(*digest, kPayloadDigest);

            const String refused[] = {
                "HTTP/2 200 \r\n\r\n",
                "HTTP/2 200 \r\nx-content-sha256: abc\r\n\r\n",
                Format("HTTP/2 200 \r\nx-content-sha256: {}g\r\n\r\n", kPayloadDigest.substr(1)),
                Format("HTTP/1.1 200 ok\r\nx-content-sha256: {}\r\n\r\nHTTP/2 200 \r\n\r\n", kPayloadDigest),
            };
            for (const String& headerDump : refused) {
                const auto missing = ReadDownloadAnswer(Answer(200, headerDump));
                ASSERT_FALSE(missing.has_value()) << headerDump.c_str();
                EXPECT_EQ(missing.error().reason, AppDownloadError::NoDigest);
            }
        }

        class AppDownloadTest : public ::testing::Test {
        protected:
            TestTempFolder _folder{"app_download"};
            std::atomic<bool> _cancel{false};

            void SetUp() override {
                if (!kHasMacTools) {
                    GTEST_SKIP() << "needs the tools of macOS";
                }
                ASSERT_TRUE(SaveAppSession(SessionFile(), kOrigin, "session=the-token").has_value());
                ASSERT_TRUE(CreateDirectories(Staging().View()).has_value());
            }

            Path SessionFile() const {
                return Path(_folder.PathOf("person")) / "session";
            }

            Path Staging() const {
                return Path(_folder.PathOf("staging"));
            }

            /// A download whose curl writes `payload` and answers with @p status and @p digest
            std::expected<Path, AppDownloadFailure> Download(int status, StringView digest) {
                const String body = Format("printf payload > \"$output\"\nprintf 'HTTP/2 {} \\r\\nx-content-sha256: {}\\r\\n\\r\\n\\n{}\\n'", status, digest, status);
                return Run(MakeFakeCurl(_folder, body));
            }

            std::expected<Path, AppDownloadFailure> Run(const String& program) {
                return DownloadAppBuild(AppDownloadRequest{.site = Site(), .build = kBuild, .sessionFile = SessionFile(), .folder = Staging(), .program = program}, _cancel);
            }

            size_t CountStaged() const {
                size_t files = 0;
                EXPECT_TRUE(WalkDirectory(Staging().View(), WalkMode::Folder, [&](StringView, FileKind) {
                                ++files;
                                return true;
                            }).has_value());
                return files;
            }
        };

        TEST_F(AppDownloadTest, TheSessionGetsTheFileAndStaysOffTheCommandLine) {
            const auto archive = Download(200, kPayloadDigest);

            ASSERT_TRUE(archive.has_value()) << archive.error().message.c_str();
            EXPECT_EQ(ReadTextFile(archive->View()).value_or(""), "payload");
            EXPECT_EQ(CountStaged(), 1u);
            const String config = ReadTextFile(_folder.PathOf("config")).value_or("");
            EXPECT_EQ(config, "url = \"https://builds.example.org/editor-mac/42.zip\"\nheader = \"Cookie: session=the-token\"\n");
            const String arguments = ReadTextFile(_folder.PathOf("arguments")).value_or("");
            EXPECT_FALSE(arguments.empty());
            EXPECT_EQ(StringView(arguments).find("the-token"), StringView::npos);
            EXPECT_EQ(StringView(arguments).find("--location"), StringView::npos);
        }

        TEST_F(AppDownloadTest, AFileThatIsNotTheDeclaredOneIsRemoved) {
            const auto archive = Download(200, String(64, '0'));

            ASSERT_FALSE(archive.has_value());
            EXPECT_EQ(archive.error().reason, AppDownloadError::WrongDigest);
            EXPECT_EQ(CountStaged(), 0u);
            EXPECT_TRUE(LoadAppSession(SessionFile(), kOrigin).has_value());
        }

        TEST_F(AppDownloadTest, AnEndedSessionIsForgottenAndARefusedAccountKeepsIts) {
            const auto forbidden = Download(403, kPayloadDigest);
            ASSERT_FALSE(forbidden.has_value());
            EXPECT_EQ(forbidden.error().reason, AppDownloadError::NoAccess);
            EXPECT_TRUE(LoadAppSession(SessionFile(), kOrigin).has_value());

            const auto ended = Download(401, kPayloadDigest);
            ASSERT_FALSE(ended.has_value());
            EXPECT_EQ(ended.error().reason, AppDownloadError::SignInAgain);
            EXPECT_EQ(CountStaged(), 0u);
            EXPECT_FALSE(GetFileInfo(SessionFile().View()).has_value());

            const auto signedOut = Download(200, kPayloadDigest);
            ASSERT_FALSE(signedOut.has_value());
            EXPECT_EQ(signedOut.error().reason, AppDownloadError::SignInAgain);
        }

        TEST_F(AppDownloadTest, ACancelledDownloadLeavesNoFile) {
            // Cancels itself once half the file is there
            const String program = MakeFakeCurl(_folder, "printf pay > \"$output\"\nexec sleep 600");
            const Path half = Staging() / "42.zip";
            std::atomic<bool> ended{false};
            Thread cancels("download test", [this, &half, &ended] {
                EXPECT_TRUE(WaitUntil([&] { return ended || GetFileInfo(half.View()).has_value(); }));
                _cancel = true;  // after a failed wait too: the download would sit out the sleep
            });

            const auto archive = Run(program);
            ended = true;
            cancels.join();

            ASSERT_FALSE(archive.has_value());
            EXPECT_EQ(archive.error().reason, AppDownloadError::Cancelled);
            EXPECT_EQ(CountStaged(), 0u);
        }

    }  // namespace

}  // namespace BECore::Tests
