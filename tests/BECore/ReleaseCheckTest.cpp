#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/RefCounted/New.h>
#include <BECore/ReleaseServicesProbe.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/EngineVersion.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/MainMenuModel.h>
#include <Widgets/EditorLayout/ReleaseCheck.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kAddress = "https://releases.example/latest.json";
        constexpr StringView kLink = "https://releases.example/download";

        String NextPatch() {
            return Format("{}.{}.{}", kEngineVersionMajor, kEngineVersionMinor, kEngineVersionPatch + 1);
        }

        String Answer(StringView version, StringView url = kLink) {
            return Format(R"({{"version": "{}", "url": "{}"}})", version, url);
        }

        class ToastRecorder : public SubscriptionHolder {
        public:
            ToastRecorder() {
                Subscribe<EditorToastEvent, &ToastRecorder::OnToast>(this);
            }

            Vector<String> texts;

        private:
            void OnToast(const EditorToastEvent& event) {
                texts.push_back(event.text);
            }
        };

    }  // namespace

    class ReleaseCheckTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _services = &FreshReleaseCheck();
        }

        void TearDown() override {
            ReleaseCheck::DestroyInstance();
        }

        static ReleaseCheck& Check() {
            return ReleaseCheck::GetInstance();
        }

        ProbeReleaseServices* _services = nullptr;
        ToastRecorder _toasts;
    };

    TEST_F(ReleaseCheckTest, OnlyANewerVersionWithAnHttpsLinkIsAnOffer) {
        for (const String& version : {NextPatch(), Format("{}.0.0", kEngineVersionMajor + 1)}) {
            const auto offer = ParseReleaseAnswer(Answer(version));
            ASSERT_TRUE(offer.has_value() && offer->has_value()) << version.c_str();
            EXPECT_EQ((*offer)->version, version);
            EXPECT_EQ(StringView((*offer)->url), kLink);
        }
        for (const StringView version : {kEngineVersion, StringView("0.0.0")}) {
            const auto offer = ParseReleaseAnswer(Answer(version));
            ASSERT_TRUE(offer.has_value()) << offer.error().c_str();
            EXPECT_FALSE(offer->has_value());
        }

        const String newer = NextPatch();
        const String tooLong = Answer(newer) + String(kMaxReleaseAnswerBytes, ' ');
        const String refused[] = {
            "",
            "<html>not found</html>",
            "[]",
            Format(R"({{"url": "{}"}})", kLink),
            Format(R"({{"version": "{}"}})", newer),
            Format(R"({{"version": 2, "url": "{}"}})", kLink),
            Answer("999.0"),
            Answer("999.0.0-beta"),
            Answer("v999.0.0"),
            Answer(newer, "http://releases.example/download"),
            Answer(newer, "file:///etc/passwd"),
            Answer(newer, "https://"),
            Answer(newer, "https://releases.example/a b"),
            Answer(newer, "https://releases.example/\\nsecond line"),
            tooLong,
        };
        for (const String& text : refused) {
            EXPECT_FALSE(ParseReleaseAnswer(text).has_value()) << text.substr(0, 100).c_str();
        }
    }

    TEST_F(ReleaseCheckTest, TheAddressIsAskedOnceAndANewerReleaseIsToldOnce) {
        Check().Start(String(kAddress));
        Check().Start(String(kAddress));
        Check().Update();
        EXPECT_EQ(Check().GetOffer(), nullptr);
        Check().OpenOffer();

        _services->answer = Answer(NextPatch());
        Check().Update();
        Check().Update();
        ASSERT_EQ(_services->asked.size(), 1u);
        ASSERT_NE(Check().GetOffer(), nullptr);
        ASSERT_EQ(_toasts.texts.size(), 1u);
        EXPECT_NE(_toasts.texts[0].find(NextPatch()), String::npos);
        EXPECT_NE(_toasts.texts[0].find(kLink.data()), String::npos);
        EXPECT_TRUE(_services->opened.empty());
        Check().OpenOffer();
        ASSERT_EQ(_services->opened.size(), 1u);
        EXPECT_EQ(StringView(_services->opened[0]), kLink);
    }

    TEST_F(ReleaseCheckTest, AFailedRequestOffersNothing) {
        Check().Start(String(kAddress));
        _services->answer = std::unexpected(String("curl ended with 22"));
        Check().Update();
        EXPECT_EQ(Check().GetOffer(), nullptr);
        EXPECT_TRUE(_toasts.texts.empty());
    }

    TEST_F(ReleaseCheckTest, AnAddressOfAnotherSchemeIsNeverAsked) {
        Check().Start(String("http://releases.example/latest.json"));
        EXPECT_TRUE(Check().IsStarted());
        EXPECT_TRUE(_services->asked.empty());
    }

    TEST_F(ReleaseCheckTest, TheMenuModelShowsAnOfferAndOpensItsPage) {
        const IntrusivePtr<MainMenuModel> model = New<MainMenuModel>();
        Check().Start(String(kAddress));
        model->Update();
        EXPECT_FALSE(model->GetView().hasRelease);
        _services->answer = Answer(NextPatch());
        model->Update();
        EXPECT_TRUE(model->GetView().hasRelease);
        EXPECT_TRUE(model->RunCommand(EditorCommandIds::kHelpOpenRelease.View(), {}));
        EXPECT_EQ(_services->opened.size(), 1u);
    }

    TEST_F(ReleaseCheckTest, TheMenuModelAsksTheAddressOfReleaseConfigAndNothingWithoutTheFile) {
        const IntrusivePtr<MainMenuModel> model = New<MainMenuModel>();
        model->Update();
        EXPECT_TRUE(Check().IsStarted());
        EXPECT_TRUE(_services->asked.empty()) << "the engine ships no ReleaseConfig.xml";

        TestTempFolder folder("release_config");
        WriteFile(folder.PathOf("ReleaseConfig.xml"), Format(R"(<?xml version="1.0"?><root url="{}"/>)", kAddress));
        FileSystem fileSystem;
        ASSERT_TRUE(fileSystem.Mount(MountPoints::config, Path(folder.PathOf("ReleaseConfig.xml")).Parent()));
        ConfigManager configs{fileSystem};
        configs.Initialize();
        const Optional<String> address = ReadReleaseAddress(configs);
        ASSERT_TRUE(address.has_value());
        EXPECT_EQ(StringView(*address), kAddress);
    }

    /// The arguments the real `curl` gets, over a file: no test reaches the network
    TEST_F(ReleaseCheckTest, TheDesktopServicesReadAFileAddressThroughCurl) {
#if defined(_WIN32)
        GTEST_SKIP() << "a file address of a Windows path is spelled another way";
#endif
        if (!FindProgram("curl")) {
            GTEST_SKIP() << "no curl on this machine";
        }
        TestTempFolder folder("release_answer");
        const String text = Answer(NextPatch());
        WriteFile(folder.PathOf("latest.json"), text);

        const auto ask = [](const String& address) {
            const UniquePtr<IReleaseServices> services = MakeDesktopReleaseServices();
            Optional<std::expected<String, String>> answer;
            if (const auto asked = services->Ask(address); !asked) {
                answer = std::unexpected(asked.error());
                return answer;
            }
            WaitUntil([&] {
                answer = services->TakeAnswer();
                return answer.has_value();
            });
            return answer;
        };
        const auto found = ask(Format("file://{}", folder.PathOf("latest.json")));
        ASSERT_TRUE(found.has_value() && found->has_value());
        EXPECT_NE((**found).find(text), String::npos);

        const auto missing = ask(Format("file://{}", folder.PathOf("missing.json")));
        ASSERT_TRUE(missing.has_value());
        EXPECT_FALSE(missing->has_value());
    }

}  // namespace BECore::Tests
