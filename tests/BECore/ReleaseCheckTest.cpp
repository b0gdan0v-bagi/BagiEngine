#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/AppRelease.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/ReleaseServicesProbe.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/EngineVersion.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/ToastRecorder.h>
#include <Common/Wait.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/MainMenuModel.h>
#include <Widgets/EditorLayout/ReleaseCheck.h>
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

        /// @p build is the JSON text of the value, so that a case can spell a wrong one
        String BuildAnswer(StringView version, StringView build) {
            return Format(R"({{"version": "{}", "url": "{}", "build": {}}})", version, kLink, build);
        }

        ReleaseSettings Settings(StringView url = kAddress, uint64_t build = 0) {
            ReleaseSettings settings;
            settings.url = String(url.data(), url.size());
            settings.build = build;
            return settings;
        }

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
            const auto offer = ParseReleaseAnswer(Answer(version), 0, "");
            ASSERT_TRUE(offer.has_value() && offer->has_value()) << version.c_str();
            EXPECT_EQ((*offer)->version, version);
            EXPECT_EQ(StringView((*offer)->url), kLink);
        }
        for (const StringView version : {kEngineVersion, StringView("0.0.0")}) {
            const auto offer = ParseReleaseAnswer(Answer(version), 0, "");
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
            Answer(newer, "https://releases.example/a\\nb"),
            tooLong,
        };
        for (const String& text : refused) {
            EXPECT_FALSE(ParseReleaseAnswer(text, 0, "").has_value()) << text.substr(0, 100).c_str();
        }
    }

    TEST_F(ReleaseCheckTest, TwoKnownBuildsDecideWhateverTheVersions) {
        constexpr uint64_t kOwnBuild = 100;
        const String running(kEngineVersion.data(), kEngineVersion.size());

        const auto higher = ParseReleaseAnswer(BuildAnswer(running, "101"), kOwnBuild, "");
        ASSERT_TRUE(higher.has_value() && higher->has_value());
        EXPECT_EQ((*higher)->build, 101u);

        for (const String& text : {BuildAnswer(NextPatch(), "100"), BuildAnswer(NextPatch(), "99")}) {
            const auto offer = ParseReleaseAnswer(text, kOwnBuild, "");
            ASSERT_TRUE(offer.has_value()) << offer.error().c_str();
            EXPECT_FALSE(offer->has_value()) << text.c_str();
        }
    }

    TEST_F(ReleaseCheckTest, WithoutEitherBuildTheVersionDecides) {
        const String running(kEngineVersion.data(), kEngineVersion.size());
        constexpr uint64_t kOwnBuild = 100;
        const Pair<String, uint64_t> offered[] = {{Answer(NextPatch()), kOwnBuild}, {BuildAnswer(NextPatch(), "1"), 0}};
        for (const auto& [text, ownBuild] : offered) {
            const auto offer = ParseReleaseAnswer(text, ownBuild, "");
            EXPECT_TRUE(offer.has_value() && offer->has_value()) << text.c_str();
        }
        const Pair<String, uint64_t> notOffered[] = {{Answer(running), kOwnBuild}, {BuildAnswer(running, "101"), 0}};
        for (const auto& [text, ownBuild] : notOffered) {
            const auto offer = ParseReleaseAnswer(text, ownBuild, "");
            EXPECT_TRUE(offer.has_value() && !offer->has_value()) << text.c_str();
        }
    }

    TEST_F(ReleaseCheckTest, AnAppsOwnVersionTakesThePlaceOfTheEngines) {
        constexpr StringView kAppVersion = "0.3.0";
        static_assert(kEngineVersionMajor > 0, "the app's version has to be below the engine's");
        constexpr uint64_t kOwnBuild = 100;

        const Pair<String, uint64_t> offered[] = {{Answer("0.4.0"), 0}, {Answer("0.4.0"), kOwnBuild}, {BuildAnswer("0.4.0", "101"), 0}};
        for (const auto& [text, ownBuild] : offered) {
            const auto offer = ParseReleaseAnswer(text, ownBuild, kAppVersion);
            EXPECT_TRUE(offer.has_value() && offer->has_value()) << text.c_str();
        }
        for (const StringView version : {kAppVersion, StringView("0.2.9")}) {
            for (const auto& [text, ownBuild] : {Pair<String, uint64_t>{Answer(version), kOwnBuild}, {BuildAnswer(version, "101"), 0}}) {
                const auto offer = ParseReleaseAnswer(text, ownBuild, kAppVersion);
                EXPECT_TRUE(offer.has_value() && !offer->has_value()) << text.c_str();
            }
        }
    }

    TEST_F(ReleaseCheckTest, TheAppsVersionOfTheSettingsReachesTheComparison) {
        ReleaseSettings settings = Settings();
        settings.appVersion = "0.3.0";
        Check().Start(settings);
        _services->answer = Answer("0.4.0");
        Check().Update();
        EXPECT_NE(Check().GetOffer(), nullptr);
    }

    TEST_F(ReleaseCheckTest, TheAppsVersionIsTheProgramsAndNeverTheProjects) {
        const auto read = [](bool apps) {
            const TestTempFolder folder("release_app_version");
            const Path program = folder.Root() / "app";
            const Path project = folder.Root() / "project";
            MakeDirectory(program / "config");
            WriteFile(program / "config" / "ReleaseConfig.xml", Format(R"(<root url="{}"/>)", kAddress));
            if (apps) {
                WriteFile(program / kAppVersionFile, "0.3.0\n");
            }
            WriteFile(project / kAppVersionFile, "7.0.0\n");
            FileSystem files;
            files.AddContentRoot(program);
            EXPECT_TRUE(files.SetProjectFolder(project).has_value());
            files.Initialize();
            ConfigManager configs{files};
            configs.Initialize();
            return ReadReleaseSettings(configs);
        };

        const Optional<ReleaseSettings> withVersion = read(true);
        ASSERT_TRUE(withVersion.has_value());
        EXPECT_EQ(withVersion->appVersion, "0.3.0");
        const Optional<ReleaseSettings> withoutVersion = read(false);
        ASSERT_TRUE(withoutVersion.has_value());
        EXPECT_TRUE(withoutVersion->appVersion.empty()) << withoutVersion->appVersion.c_str();
    }

    TEST_F(ReleaseCheckTest, AnAnswerWithABuildThatIsNoPositiveWholeNumberIsRefused) {
        for (const StringView build : {StringView(R"("101")"), StringView("101.5"), StringView("-1"), StringView("0"), StringView("null")}) {
            EXPECT_FALSE(ParseReleaseAnswer(BuildAnswer(NextPatch(), build), 0, "").has_value()) << String(build.data(), build.size()).c_str();
        }
    }

    TEST_F(ReleaseCheckTest, TheBuildOfThePackageReachesTheComparisonAndTheNotice) {
        Check().Start(Settings(kAddress, 100));
        _services->answer = BuildAnswer(kEngineVersion, "101");
        Check().Update();
        ASSERT_NE(Check().GetOffer(), nullptr);
        ASSERT_EQ(_toasts.recorded.size(), 1u);
        EXPECT_EQ(_toasts.recorded[0].level, ToastLevel::Info);
        EXPECT_NE(_toasts.recorded[0].text.find("(build 101)"), String::npos);
    }

    TEST_F(ReleaseCheckTest, TheAddressIsAskedOnceAndANewerReleaseIsToldOnce) {
        Check().Start(Settings());
        Check().Start(Settings());
        Check().Update();
        EXPECT_EQ(Check().GetOffer(), nullptr);
        Check().OpenOffer();

        _services->answer = Answer(NextPatch());
        Check().Update();
        Check().Update();
        ASSERT_EQ(_services->asked.size(), 1u);
        ASSERT_NE(Check().GetOffer(), nullptr);
        ASSERT_EQ(_toasts.recorded.size(), 1u);
        EXPECT_EQ(_toasts.recorded[0].level, ToastLevel::Info);
        EXPECT_NE(_toasts.recorded[0].text.find(NextPatch()), String::npos);
        EXPECT_NE(_toasts.recorded[0].text.find(kLink.data()), String::npos);
        EXPECT_TRUE(_services->opened.empty());
        Check().OpenOffer();
        ASSERT_EQ(_services->opened.size(), 1u);
        EXPECT_EQ(StringView(_services->opened[0]), kLink);
    }

    TEST_F(ReleaseCheckTest, AFailedRequestOffersNothing) {
        Check().Start(Settings());
        _services->answer = std::unexpected(String("curl ended with 22"));
        Check().Update();
        EXPECT_EQ(Check().GetOffer(), nullptr);
        EXPECT_TRUE(_toasts.recorded.empty());
    }

    TEST_F(ReleaseCheckTest, AnAddressOfAnotherSchemeIsNeverAsked) {
        Check().Start(Settings("http://releases.example/latest.json"));
        EXPECT_TRUE(Check().IsStarted());
        EXPECT_TRUE(_services->asked.empty());
    }

    TEST_F(ReleaseCheckTest, TheMenuModelShowsAnOfferAndOpensItsPage) {
        const IntrusivePtr<MainMenuModel> model = New<MainMenuModel>();
        Check().Start(Settings());
        model->Update();
        EXPECT_FALSE(model->GetView().hasRelease);
        _services->answer = Answer(NextPatch());
        model->Update();
        EXPECT_TRUE(model->GetView().hasRelease);
        EXPECT_TRUE(model->RunCommand(EditorCommandIds::kHelpOpenRelease.View(), {}));
        EXPECT_EQ(_services->opened.size(), 1u);
    }

    TEST_F(ReleaseCheckTest, TheMenuModelAsksNothingWithoutReleaseConfig) {
        const IntrusivePtr<MainMenuModel> model = New<MainMenuModel>();
        model->Update();
        EXPECT_TRUE(Check().IsStarted());
        EXPECT_TRUE(_services->asked.empty()) << "the engine ships no ReleaseConfig.xml";
    }

    TEST_F(ReleaseCheckTest, ReadReleaseSettingsReadsTheUrlOfReleaseConfig) {
        const auto read = [](const char* folderName, StringView rootAttributes) {
            const TestTempFolder folder(folderName);
            WriteFile(folder.PathOf("ReleaseConfig.xml"), Format(R"(<?xml version="1.0"?><root {}/>)", rootAttributes));
            FileSystem fileSystem;
            EXPECT_TRUE(fileSystem.Mount(MountPoints::config, Path(folder.PathOf("ReleaseConfig.xml")).Parent()));
            ConfigManager configs{fileSystem};
            configs.Initialize();
            return ReadReleaseSettings(configs);
        };

        const Optional<ReleaseSettings> withoutBuild = read("release_config", Format(R"(url="{}")", kAddress));
        ASSERT_TRUE(withoutBuild.has_value());
        EXPECT_EQ(StringView(withoutBuild->url), kAddress);
        EXPECT_EQ(withoutBuild->build, 0u);
        const Optional<ReleaseSettings> withBuild = read("release_config_build", Format(R"(url="{}" build="3502")", kAddress));
        ASSERT_TRUE(withBuild.has_value());
        EXPECT_EQ(withBuild->build, 3502u);
    }

    // A project may come from somebody else and must not point the update link
    TEST_F(ReleaseCheckTest, TheReleaseConfigOfAProjectIsNotTaken) {
        const auto read = [](bool shipped, StringView projects = R"(<root url="https://project.example/latest.json" build="9"/>)", bool binaryBeside = false) {
            const TestTempFolder folder("release_config_project");
            const Path program = folder.Root() / "engine";
            const Path project = folder.Root() / "project";
            MakeDirectory(program / "config");
            if (shipped) {
                WriteFile(program / "config" / "ReleaseConfig.xml", Format(R"(<root url="{}"/>)", kAddress));
            }
            WriteFile(project / "config" / "ReleaseConfig.xml", projects);
            if (binaryBeside) {
                WriteFile(project / "config" / "ReleaseConfig.bin", "");
            }
            FileSystem files;
            files.AddContentRoot(program);
            EXPECT_TRUE(files.SetProjectFolder(project).has_value());
            files.Initialize();
            ConfigManager configs{files};
            configs.Initialize();
            return ReadReleaseSettings(configs);
        };

        const Optional<ReleaseSettings> overShipped = read(true);
        ASSERT_TRUE(overShipped.has_value());
        EXPECT_EQ(StringView(overShipped->url), kAddress);
        EXPECT_EQ(overShipped->build, 0u);
        EXPECT_FALSE(read(false).has_value());

        // A project's file that does not load wins nothing, and must not switch the check off by that
        const Optional<ReleaseSettings> overBroken = read(true, "<root");
        EXPECT_TRUE(overBroken && StringView(overBroken->url) == kAddress) << "the project's file does not parse";
        const Optional<ReleaseSettings> overBoth = read(true, "<root/>", true);
        EXPECT_TRUE(overBoth && StringView(overBoth->url) == kAddress) << "the project has both the .xml and the .bin";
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
