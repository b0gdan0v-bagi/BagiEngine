#include <BECore/File/File.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuLogin.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace BECore::Tests {

    namespace {

        constexpr StringView kSecret = "s3cr3t-gpu-token";

        bool Holds(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        class ArtGenGpuLoginTest : public ::testing::Test {
        protected:
            Path User() const {
                return Path(_folder.PathOf("user"));
            }

            static ArtGenGpuLogin Login(StringView url, StringView token = kSecret) {
                ArtGenGpuLogin login;
                login.url = String(url);
                login.token = TodoSecret(String(token));
                return login;
            }

            void PutFile(StringView text) const {
                EXPECT_TRUE(WritePrivateFile((User() / kArtGenGpuLoginFile).View(), text).has_value());
            }

        private:
            TestTempFolder _folder{"artgen_gpu_login"};
        };

    }  // namespace

    TEST_F(ArtGenGpuLoginTest, ASignInIsKeptPrivateReadBackAndForgotten) {
        EXPECT_FALSE(Require(ReadArtGenGpuLogin(User())).has_value());

        ASSERT_TRUE(WriteArtGenGpuLogin(User(), Login(" https://Build.Example.org/ ")).has_value());
        EXPECT_TRUE(IsPrivateFile((User() / kArtGenGpuLoginFile).View()));
        const ArtGenGpuLogin read = Require(Require(ReadArtGenGpuLogin(User())));
        EXPECT_EQ(read.url, "https://build.example.org");
        EXPECT_EQ(read.token.Reveal(), kSecret);

        ASSERT_TRUE(DeleteArtGenGpuLogin(User()).has_value());
        EXPECT_FALSE(Require(ReadArtGenGpuLogin(User())).has_value());
        EXPECT_TRUE(DeleteArtGenGpuLogin(User()).has_value());
    }

    TEST_F(ArtGenGpuLoginTest, KeysOfANewerEditorSurviveAWrite) {
        PutFile("\xEF\xBB\xBF"
                R"({"url": "http://127.0.0.1:8080", "token": "abc", "later": {"a": 1}})");
        const ArtGenGpuLogin read = Require(Require(ReadArtGenGpuLogin(User())));
        ASSERT_TRUE(WriteArtGenGpuLogin(User(), read).has_value());
        const String text = Require(ReadTextFile((User() / kArtGenGpuLoginFile).View(), kMaxArtGenGpuLoginFileBytes));
        EXPECT_TRUE(Holds(text, "\"later\"")) << text.c_str();
    }

    TEST_F(ArtGenGpuLoginTest, AFileOthersCanReadIsRefused) {
#ifdef _WIN32
        GTEST_SKIP() << "Windows has no file mode to ask: the file takes the rights of the user's folder";
#else
        ASSERT_TRUE(WriteArtGenGpuLogin(User(), Login("https://build.example.org")).has_value());
        ASSERT_EQ(::chmod(String((User() / kArtGenGpuLoginFile).View()).c_str(), 0644), 0);
        const auto read = ReadArtGenGpuLogin(User());
        ASSERT_FALSE(read.has_value());
        EXPECT_TRUE(Holds(read.error(), kArtGenGpuLoginFile));
        EXPECT_FALSE(Holds(read.error(), kSecret));
#endif
    }

    TEST_F(ArtGenGpuLoginTest, AnUnusableFileIsASentenceThatNeverQuotesTheToken) {
        const String token = Format("\"{}\"", kSecret);
        for (const String& text : {String("not json"), String("[1]"), Format(R"({{"token": {}}})", token), Format(R"({{"url": "https://h.example.org", "token": 5, "x": {}}})", token),
                                   Format(R"({{"url": "http://h.example.org", "token": {}}})", token), Format(R"({{"url": "https://h.example.org", "token": "{} x"}})", kSecret)}) {
            PutFile(text);
            const auto read = ReadArtGenGpuLogin(User());
            ASSERT_FALSE(read.has_value()) << text.c_str();
            EXPECT_FALSE(Holds(read.error(), kSecret)) << read.error().c_str();
        }
    }

    TEST_F(ArtGenGpuLoginTest, ATokenIsNotKeptForAnAddressItWouldCrossInClearText) {
        for (const StringView url : {"http://build.example.org", "http://192.168.0.10:8080", "http://localhost.example.org", "https://build.example.org/api", "build.example.org"}) {
            const auto written = WriteArtGenGpuLogin(User(), Login(url));
            ASSERT_FALSE(written.has_value()) << String(url).c_str();
            EXPECT_FALSE(Holds(written.error(), kSecret));
        }
        EXPECT_FALSE(WriteArtGenGpuLogin(User(), Login("https://build.example.org", "two\nlines")).has_value());
        EXPECT_TRUE(WriteArtGenGpuLogin(User(), Login("http://localhost:8080")).has_value());
    }

    TEST_F(ArtGenGpuLoginTest, AnIpv6AddressIsRefusedByItsOwnSentence) {
        const auto checked = CheckArtGenGpuAddress("https://[::1]:8443");
        ASSERT_FALSE(checked.has_value());
        EXPECT_EQ(checked.error(), kTodoIpv6Refusal);
    }

    TEST_F(ArtGenGpuLoginTest, AFormattedSignInNeverHoldsTheToken) {
        const String shown = Format("{}", Login("https://build.example.org"));
        EXPECT_TRUE(Holds(shown, "https://build.example.org"));
        EXPECT_FALSE(Holds(shown, kSecret));
    }

}  // namespace BECore::Tests
