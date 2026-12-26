#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Control/ControlSettings.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using Args = Vector<String>;

        /// The ApplicationConfig the engine reads from @p xml (the code path of the real start-up, strict values)
        ApplicationConfigLoad LoadFrom(const char* xml) {
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(xml)) << xml;
            return LoadApplicationConfig(deserializer);
        }

        std::expected<ControlSettings, ControlError> Resolve(const Args& args, const char* configXml = nullptr) {
            if (configXml == nullptr) {
                return ResolveControlSettings(args, ApplicationConfigLoad{});
            }
            return ResolveControlSettings(args, LoadFrom(configXml));
        }

        void ExpectInvalid(const std::expected<ControlSettings, ControlError>& result) {
            ASSERT_FALSE(result.has_value());
            EXPECT_EQ(result.error().code, ControlErrors::kInvalidParams);
            EXPECT_FALSE(result.error().message.empty());
        }

    }  // namespace

    TEST(ControlSettingsTest, IsOffWithDefaultPortByDefault) {
        const auto settings = Resolve({});
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->enabled);
        EXPECT_EQ(settings->port, kDefaultControlPort);
    }

    TEST(ControlSettingsTest, ConfigWithoutAttributesChangesNothing) {
        const auto settings = Resolve({}, R"(<root type="SDL3ApplicationFabric" mode="Play"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->enabled);
        EXPECT_EQ(settings->port, kDefaultControlPort);
    }

    TEST(ControlSettingsTest, ABadModeAloneIsNoControlError) {
        // The mode is not this function's business: Application logs it once and falls back to Editor
        const auto settings = Resolve({}, R"(<root mode="Window"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->enabled);
        EXPECT_EQ(settings->port, kDefaultControlPort);

        const auto withFlag = Resolve({"--control"}, R"(<root mode="Window" type="" control="false"/>)");
        ASSERT_TRUE(withFlag.has_value());
        EXPECT_TRUE(withFlag->enabled);
    }

    TEST(ControlSettingsTest, TheErrorNamesTheFieldOfTheConfig) {
        const auto result = Resolve({}, R"(<root controlPort="70000"/>)");
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ControlErrors::kInvalidParams);
        EXPECT_NE(result.error().message.find("ApplicationConfig: controlPort:"), String::npos) << result.error().message.c_str();
    }

    TEST(ControlSettingsTest, CommandLineEnables) {
        const auto settings = Resolve({"--control"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->enabled);
        EXPECT_EQ(settings->port, kDefaultControlPort);
    }

    TEST(ControlSettingsTest, CommandLineSetsThePort) {
        const auto settings = Resolve({"--control", "--control-port=9001"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->enabled);
        EXPECT_EQ(settings->port, 9001);
    }

    TEST(ControlSettingsTest, PortOrderOnTheCommandLineDoesNotMatter) {
        const auto settings = Resolve({"--control-port=9001", "--control"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->enabled);
        EXPECT_EQ(settings->port, 9001);
    }

    TEST(ControlSettingsTest, PortZeroAndTheLargestPortAreValid) {
        const auto ephemeral = Resolve({"--control", "--control-port=0"});
        ASSERT_TRUE(ephemeral.has_value());
        EXPECT_EQ(ephemeral->port, 0);

        const auto largest = Resolve({"--control", "--control-port=65535"});
        ASSERT_TRUE(largest.has_value());
        EXPECT_EQ(largest->port, 65535);
    }

    TEST(ControlSettingsTest, AttributesEnableAndSetThePort) {
        const auto settings = Resolve({}, R"(<root control="true" controlPort="9100"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->enabled);
        EXPECT_EQ(settings->port, 9100);
    }

    TEST(ControlSettingsTest, AttributeBooleanAcceptsTheXmlSpellings) {
        for (const char* xml : {R"(<root control="true"/>)", R"(<root control="1"/>)"}) {
            const auto on = Resolve({}, xml);
            ASSERT_TRUE(on.has_value()) << xml;
            EXPECT_TRUE(on->enabled) << xml;
        }
        for (const char* xml : {R"(<root control="false"/>)", R"(<root control="0"/>)"}) {
            const auto off = Resolve({}, xml);
            ASSERT_TRUE(off.has_value()) << xml;
            EXPECT_FALSE(off->enabled) << xml;
        }
    }

    TEST(ControlSettingsTest, CommandLineEnablesOverAnAttributeThatSaysOff) {
        const auto settings = Resolve({"--control"}, R"(<root control="false"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->enabled);
    }

    TEST(ControlSettingsTest, CommandLinePortOverridesTheAttributePort) {
        const auto settings = Resolve({"--control-port=9200"}, R"(<root control="true" controlPort="9100"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->enabled);
        EXPECT_EQ(settings->port, 9200);
    }

    TEST(ControlSettingsTest, AttributePortAloneDoesNotEnableTheApi) {
        const auto settings = Resolve({}, R"(<root controlPort="9100"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->enabled);
        EXPECT_EQ(settings->port, 9100);
    }

    // The rule of CommandLine::FindValue, which every reader of the arguments shares (CommandLineTest.TheFirstMatchWinsWhenRepeated)
    TEST(ControlSettingsTest, TheFirstPortOnTheCommandLineWins) {
        const auto settings = Resolve({"--control", "--control-port=9001", "--control-port=9002"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_EQ(settings->port, 9001);
    }

    TEST(ControlSettingsTest, PortThatIsNotAPortIsAnError) {
        for (const char* value : {"abc", "70000", "65536", "-1", "", "80x", "8.5"}) {
            const String arg = Format("--control-port={}", value);
            SCOPED_TRACE(arg.c_str());
            ExpectInvalid(Resolve({"--control", arg}));
        }
    }

    TEST(ControlSettingsTest, ThePortFlagReadsAsTheConfigAttributeDoes) {
        // One strict grammar for both sources: a leading `+` and surrounding spaces are fine
        for (const char* value : {"+80", " 80"}) {
            const String arg = Format("--control-port={}", value);
            SCOPED_TRACE(arg.c_str());
            const auto settings = Resolve({"--control", arg});
            ASSERT_TRUE(settings.has_value());
            EXPECT_EQ(settings->port, 80);
        }
    }

    TEST(ControlSettingsTest, BadPortInTheConfigIsAnErrorEvenWhenTheApiIsOff) {
        ExpectInvalid(Resolve({}, R"(<root controlPort="abc"/>)"));
        ExpectInvalid(Resolve({}, R"(<root controlPort="70000"/>)"));
        ExpectInvalid(Resolve({}, R"(<root controlPort=""/>)"));
    }

    TEST(ControlSettingsTest, BadBooleanInTheConfigIsAnError) {
        ExpectInvalid(Resolve({}, R"(<root control="yes"/>)"));
        ExpectInvalid(Resolve({}, R"(<root control=""/>)"));
        ExpectInvalid(Resolve({}, R"(<root control="True"/>)"));
    }

    TEST(ControlSettingsTest, BadConfigIsAnErrorEvenWhenTheCommandLineWouldOverrideIt) {
        ExpectInvalid(Resolve({"--control"}, R"(<root control="maybe"/>)"));
    }

    TEST(ControlSettingsTest, PortOnTheCommandLineWithoutTheApiIsAnError) {
        ExpectInvalid(Resolve({"--control-port=9001"}));
        ExpectInvalid(Resolve({"--control-port=9001"}, R"(<root control="false"/>)"));
    }

    TEST(ControlSettingsTest, PortOnTheCommandLineWithTheApiEnabledByTheConfigIsFine) {
        const auto settings = Resolve({"--control-port=9001"}, R"(<root control="true"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->enabled);
        EXPECT_EQ(settings->port, 9001);
    }

    TEST(ControlSettingsTest, PortFlagWithoutAValueIsAnError) {
        ExpectInvalid(Resolve({"--control", "--control-port"}));
    }

    TEST(ControlSettingsTest, UnknownArgumentsAreIgnored) {
        const auto settings = Resolve({"--fullscreen", "--control", "level=3", "--controls", "--control=1", "--control-ports=9"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->enabled);
        EXPECT_EQ(settings->port, kDefaultControlPort);
    }

    TEST(ControlSettingsTest, UnknownArgumentsAloneLeaveTheApiOff) {
        const auto settings = Resolve({"--fullscreen", "--controls"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->enabled);
    }

    TEST(ControlSettingsTest, ManualClockIsOffByDefault) {
        const auto settings = Resolve({"--control"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->manualClock);
    }

    TEST(ControlSettingsTest, CommandLineTurnsTheManualClockOn) {
        const auto settings = Resolve({"--control", "--manual-clock"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->enabled);
        EXPECT_TRUE(settings->manualClock);
    }

    TEST(ControlSettingsTest, ManualClockCanComeFromTheConfig) {
        const auto settings = Resolve({}, R"(<root control="true" manualClock="true"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->enabled);
        EXPECT_TRUE(settings->manualClock);

        const auto off = Resolve({}, R"(<root control="true" manualClock="0"/>)");
        ASSERT_TRUE(off.has_value());
        EXPECT_FALSE(off->manualClock);
    }

    TEST(ControlSettingsTest, ManualClockOnTheCommandLineBeatsTheConfig) {
        const auto settings = Resolve({"--manual-clock"}, R"(<root control="true" manualClock="false"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->manualClock);
    }

    TEST(ControlSettingsTest, ManualClockWithoutTheApiIsAnError) {
        // Nobody could step the game: it would freeze
        ExpectInvalid(Resolve({"--manual-clock"}));
        ExpectInvalid(Resolve({}, R"(<root manualClock="true"/>)"));
        ExpectInvalid(Resolve({"--manual-clock"}, R"(<root control="false"/>)"));
    }

    TEST(ControlSettingsTest, ManualClockSwitchedOffWithoutTheApiIsFine) {
        const auto settings = Resolve({}, R"(<root manualClock="false"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->manualClock);
    }

    TEST(ControlSettingsTest, ManualClockAttributeThatIsNotABooleanIsAnError) {
        ExpectInvalid(Resolve({"--control"}, R"(<root manualClock="maybe"/>)"));
        ExpectInvalid(Resolve({"--control"}, R"(<root manualClock=""/>)"));
    }

    TEST(ControlSettingsTest, ManualClockFlagLookalikesAreIgnored) {
        const auto settings = Resolve({"--control", "--manual-clocks", "--manual-clock-x=1", "manual-clock"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->manualClock);
    }

    TEST(ControlSettingsTest, HeadlessIsOffByDefault) {
        const auto settings = Resolve({"--control"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->headless);
    }

    TEST(ControlSettingsTest, CommandLineTurnsHeadlessOn) {
        const auto settings = Resolve({"--control", "--headless"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->headless);
        EXPECT_FALSE(settings->manualClock);
    }

    TEST(ControlSettingsTest, HeadlessAndTheManualClockAreIndependent) {
        const auto both = Resolve({"--control", "--headless", "--manual-clock"});
        ASSERT_TRUE(both.has_value());
        EXPECT_TRUE(both->headless);
        EXPECT_TRUE(both->manualClock);

        const auto clockOnly = Resolve({"--control", "--manual-clock"});
        ASSERT_TRUE(clockOnly.has_value());
        EXPECT_FALSE(clockOnly->headless);
    }

    TEST(ControlSettingsTest, HeadlessCanComeFromTheConfigAndTheCommandLineBeatsIt) {
        const auto fromConfig = Resolve({}, R"(<root control="true" headless="true"/>)");
        ASSERT_TRUE(fromConfig.has_value());
        EXPECT_TRUE(fromConfig->headless);

        const auto off = Resolve({}, R"(<root control="true" headless="0"/>)");
        ASSERT_TRUE(off.has_value());
        EXPECT_FALSE(off->headless);

        const auto flagBeatsConfig = Resolve({"--headless"}, R"(<root control="true" headless="false"/>)");
        ASSERT_TRUE(flagBeatsConfig.has_value());
        EXPECT_TRUE(flagBeatsConfig->headless);
    }

    TEST(ControlSettingsTest, HeadlessWithoutTheApiIsAnError) {
        // A game without a window that nobody can reach would run unseen
        ExpectInvalid(Resolve({"--headless"}));
        ExpectInvalid(Resolve({}, R"(<root headless="true"/>)"));
        ExpectInvalid(Resolve({"--headless"}, R"(<root control="false"/>)"));
    }

    TEST(ControlSettingsTest, HeadlessSwitchedOffWithoutTheApiIsFine) {
        const auto settings = Resolve({}, R"(<root headless="false"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->headless);
    }

    TEST(ControlSettingsTest, HeadlessAttributeThatIsNotABooleanIsAnError) {
        ExpectInvalid(Resolve({"--control"}, R"(<root headless="yes please"/>)"));
        ExpectInvalid(Resolve({"--control"}, R"(<root headless=""/>)"));
    }

    TEST(ControlSettingsTest, HeadlessFlagLookalikesAreIgnored) {
        const auto settings = Resolve({"--control", "--headlessly", "--headless-x=1", "headless"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->headless);
    }

    TEST(ControlSettingsTest, ReplayIsOffByDefault) {
        const auto settings = Resolve({"--control", "--manual-clock"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->replayPath.empty());
        EXPECT_FALSE(settings->replayExit);
    }

    TEST(ControlSettingsTest, ReplayFlagsGiveTheFileAndTheExit) {
        const auto settings = Resolve({"--control", "--manual-clock", "--replay=runs/win.jsonl", "--replay-exit"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_EQ(settings->replayPath, "runs/win.jsonl");
        EXPECT_TRUE(settings->replayExit);

        const auto stays = Resolve({"--control", "--manual-clock", "--replay=a=b.jsonl"});
        ASSERT_TRUE(stays.has_value());
        EXPECT_EQ(stays->replayPath, "a=b.jsonl");
        EXPECT_FALSE(stays->replayExit);
    }

    TEST(ControlSettingsTest, ReplayWithTheManualClockOfTheConfigIsFine) {
        const auto settings = Resolve({"--replay=win.jsonl"}, R"(<root control="true" manualClock="true"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_EQ(settings->replayPath, "win.jsonl");
    }

    TEST(ControlSettingsTest, ReplayNeedsTheApiAndTheManualClock) {
        ExpectInvalid(Resolve({"--replay=win.jsonl"}));
        ExpectInvalid(Resolve({"--manual-clock", "--replay=win.jsonl"}));
        ExpectInvalid(Resolve({"--control", "--replay=win.jsonl"}));
    }

    TEST(ControlSettingsTest, ReplayExitNeedsAReplay) {
        ExpectInvalid(Resolve({"--control", "--manual-clock", "--replay-exit"}));
    }

    TEST(ControlSettingsTest, AReplayFlagWithoutAFileIsAnError) {
        ExpectInvalid(Resolve({"--control", "--manual-clock", "--replay"}));
        ExpectInvalid(Resolve({"--control", "--manual-clock", "--replay="}));
    }

    TEST(ControlSettingsTest, TheErrorOfAReplayFlagNamesIt) {
        const auto noFile = Resolve({"--control", "--manual-clock", "--replay="});
        ASSERT_FALSE(noFile.has_value());
        EXPECT_NE(noFile.error().message.find("--replay="), String::npos);
        const auto noClock = Resolve({"--control", "--replay=x.jsonl"});
        ASSERT_FALSE(noClock.has_value());
        EXPECT_NE(noClock.error().message.find("--manual-clock"), String::npos);
        const auto alone = Resolve({"--control", "--manual-clock", "--replay-exit"});
        ASSERT_FALSE(alone.has_value());
        EXPECT_NE(alone.error().message.find("--replay-exit"), String::npos);
    }

    TEST(ControlSettingsTest, ReplayFlagLookalikesAreIgnored) {
        const auto settings = Resolve({"--control", "--manual-clock", "--replays=x", "--replay-exits", "replay=x"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->replayPath.empty());
        EXPECT_FALSE(settings->replayExit);
    }

    TEST(ControlSettingsTest, WindowAndDensityAreOffByDefault) {
        const auto settings = Resolve({"--control", "--headless"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->windowSize.has_value());
        EXPECT_FALSE(settings->density.has_value());
    }

    TEST(ControlSettingsTest, WindowAndDensityFlagsAreRead) {
        const auto settings = Resolve({"--control", "--headless", "--window=480x320", "--density=2"});
        ASSERT_TRUE(settings.has_value());
        ASSERT_TRUE(settings->windowSize.has_value());
        EXPECT_EQ(settings->windowSize->width, 480);
        EXPECT_EQ(settings->windowSize->height, 320);
        ASSERT_TRUE(settings->density.has_value());
        EXPECT_FLOAT_EQ(*settings->density, 2.0f);
    }

    TEST(ControlSettingsTest, EachWindowFlagCanComeAlone) {
        const auto windowOnly = Resolve({"--control", "--headless", "--window=640x480"});
        ASSERT_TRUE(windowOnly.has_value());
        EXPECT_TRUE(windowOnly->windowSize.has_value());
        EXPECT_FALSE(windowOnly->density.has_value());

        const auto densityOnly = Resolve({"--control", "--headless", "--density=1.5"});
        ASSERT_TRUE(densityOnly.has_value());
        EXPECT_FALSE(densityOnly->windowSize.has_value());
        EXPECT_FLOAT_EQ(*densityOnly->density, 1.5f);
    }

    TEST(ControlSettingsTest, HeadlessCanComeFromTheConfigForTheWindowFlags) {
        const auto settings = Resolve({"--window=480x480"}, R"(<root control="true" headless="true"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_EQ(settings->windowSize->width, 480);
    }

    TEST(ControlSettingsTest, TheFirstWindowFlagWins) {
        const auto settings = Resolve({"--control", "--headless", "--window=200x300", "--window=100x100"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_EQ(settings->windowSize->width, 200);
        EXPECT_EQ(settings->windowSize->height, 300);
    }

    TEST(ControlSettingsTest, WindowFlagsWithoutHeadlessAreAnError) {
        ExpectInvalid(Resolve({"--control", "--window=480x480"}));
        ExpectInvalid(Resolve({"--control", "--density=2"}));
        ExpectInvalid(Resolve({"--control", "--window=480x480", "--density=2"}));
        ExpectInvalid(Resolve({"--control", "--window=480x480"}, R"(<root headless="false"/>)"));
    }

    TEST(ControlSettingsTest, WindowFlagsWithoutTheApiAreAnError) {
        ExpectInvalid(Resolve({"--headless", "--window=480x480"}));
    }

    TEST(ControlSettingsTest, ABareWindowOrDensityFlagNeedsAValue) {
        ExpectInvalid(Resolve({"--control", "--headless", "--window"}));
        ExpectInvalid(Resolve({"--control", "--headless", "--density"}));
        ExpectInvalid(Resolve({"--control", "--headless", "--window="}));
        ExpectInvalid(Resolve({"--control", "--headless", "--density="}));
    }

    TEST(ControlSettingsTest, AWindowThatIsNotTwoIntegersIsAnError) {
        for (const char* value : {"--window=480", "--window=480x", "--window=x480", "--window=480X480", "--window=480*480", "--window=480x480x2", "--window=4.5x480", "--window=480x 480",
                                  "--window= 480x480", "--window=+480x480", "--window=abcxdef", "--window=0x0"}) {
            SCOPED_TRACE(value);
            ExpectInvalid(Resolve({"--control", "--headless", value}));
        }
    }

    TEST(ControlSettingsTest, ADensityThatIsNotANumberIsAnError) {
        for (const char* value : {"--density=fast", "--density=2x", "--density=nan", "--density=inf", "--density=-1", "--density=0"}) {
            SCOPED_TRACE(value);
            ExpectInvalid(Resolve({"--control", "--headless", value}));
        }
    }

    TEST(ControlSettingsTest, TheWindowLimitsAreCheckedAtTheirEdge) {
        const auto accepts = [](const char* flag) { return Resolve({"--control", "--headless", flag}).has_value(); };

        EXPECT_TRUE(accepts("--window=64x64"));
        EXPECT_FALSE(accepts("--window=63x64"));
        EXPECT_FALSE(accepts("--window=64x63"));
        EXPECT_TRUE(accepts("--window=4096x4096"));
        EXPECT_FALSE(accepts("--window=4097x64"));
        EXPECT_FALSE(accepts("--window=64x4097"));
        EXPECT_TRUE(accepts("--density=0.5"));
        EXPECT_FALSE(accepts("--density=0.49"));
        EXPECT_TRUE(accepts("--density=4"));
        EXPECT_FALSE(accepts("--density=4.01"));
    }

    TEST(ControlSettingsTest, TheOutputSideIsCheckedForTheTwoFlagsTogether) {
        const auto resolves = [](const char* density) { return Resolve({"--control", "--headless", "--window=4096x4096", density}).has_value(); };

        EXPECT_TRUE(resolves("--density=2"));
        EXPECT_FALSE(resolves("--density=2.01"));
    }

    TEST(ControlSettingsTest, TheMessageNamesTheFlagAtFault) {
        const auto tooSmall = Resolve({"--control", "--headless", "--window=10x500"});
        ASSERT_FALSE(tooSmall.has_value());
        EXPECT_NE(tooSmall.error().message.find("--window"), String::npos) << tooSmall.error().message.c_str();
        EXPECT_NE(tooSmall.error().message.find("width"), String::npos) << tooSmall.error().message.c_str();

        const auto tooDense = Resolve({"--control", "--headless", "--density=9"});
        ASSERT_FALSE(tooDense.has_value());
        EXPECT_NE(tooDense.error().message.find("--density"), String::npos) << tooDense.error().message.c_str();
    }

    TEST(ControlSettingsTest, WindowFlagLookalikesAreIgnored) {
        const auto settings = Resolve({"--control", "--headless", "--windows=480x480", "--windowed", "--density-scale=2", "window=480x480"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->windowSize.has_value());
        EXPECT_FALSE(settings->density.has_value());
    }

    TEST(ControlSettingsTest, TheBackendIsAutoAndTheWindowShownByDefault) {
        const auto settings = Resolve({"--control"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_EQ(settings->backend, RenderBackendChoice::Auto);
        EXPECT_FALSE(settings->hiddenWindow);
    }

    TEST(ControlSettingsTest, EachBackendSpellingIsRead) {
        const auto software = Resolve({"--control", "--headless", "--backend=software"});
        ASSERT_TRUE(software.has_value());
        EXPECT_EQ(software->backend, RenderBackendChoice::Software);
        const auto sdlGpu = Resolve({"--control", "--backend=sdl-gpu"});
        ASSERT_TRUE(sdlGpu.has_value());
        EXPECT_EQ(sdlGpu->backend, RenderBackendChoice::SdlGpu);
        const auto vulkan = Resolve({"--backend=vulkan"});
        ASSERT_TRUE(vulkan.has_value());
        EXPECT_EQ(vulkan->backend, RenderBackendChoice::Vulkan);
        const auto sdlGpuApi = Resolve({"--backend=sdl-gpu-api"});
        ASSERT_TRUE(sdlGpuApi.has_value());
        EXPECT_EQ(sdlGpuApi->backend, RenderBackendChoice::SdlGpuApi);
    }

    TEST(ControlSettingsTest, ABackendThatIsNotSpelledIsAnErrorNamingTheFlag) {
        for (const char* text : {"metal", "SDL-GPU", "sdl_gpu", "auto", "", "Vulkan"}) {
            const auto result = Resolve({"--control", Format("--backend={}", text)});
            ExpectInvalid(result);
            EXPECT_NE(result.error().message.find("--backend"), String::npos) << text << ": " << result.error().message.c_str();
        }
    }

    TEST(ControlSettingsTest, ABareBackendFlagNeedsAValue) {
        const auto result = Resolve({"--control", "--backend"});
        ExpectInvalid(result);
        EXPECT_NE(result.error().message.find("--backend"), String::npos) << result.error().message.c_str();
    }

    TEST(ControlSettingsTest, TheSoftwareBackendNeedsHeadless) {
        ExpectInvalid(Resolve({"--control", "--backend=software"}));
        ExpectInvalid(Resolve({"--backend=software"}));
        EXPECT_TRUE(Resolve({"--backend=software"}, R"(<root control="true" headless="true"/>)").has_value());
    }

    TEST(ControlSettingsTest, AGpuBackendRefusesHeadless) {
        const auto sdlGpu = Resolve({"--control", "--headless", "--backend=sdl-gpu"});
        ExpectInvalid(sdlGpu);
        EXPECT_NE(sdlGpu.error().message.find("--backend=sdl-gpu"), String::npos) << sdlGpu.error().message.c_str();
        ExpectInvalid(Resolve({"--control", "--headless", "--backend=vulkan"}));
        ExpectInvalid(Resolve({"--control", "--headless", "--backend=sdl-gpu-api"}));
        ExpectInvalid(Resolve({"--backend=vulkan"}, R"(<root control="true" headless="true"/>)"));
    }

    TEST(ControlSettingsTest, AGpuBackendOnAVisibleWindowNeedsNoApi) {
        EXPECT_TRUE(Resolve({"--backend=sdl-gpu"}).has_value());
    }

    TEST(ControlSettingsTest, AHiddenWindowIsReadWithTheApi) {
        const auto settings = Resolve({"--control", "--hidden-window"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->hiddenWindow);
        const auto off = Resolve({"--control", "--hidden-window=false"});
        ASSERT_TRUE(off.has_value());
        EXPECT_FALSE(off->hiddenWindow);
    }

    TEST(ControlSettingsTest, AHiddenWindowNeedsTheApi) {
        const auto result = Resolve({"--hidden-window"});
        ExpectInvalid(result);
        EXPECT_NE(result.error().message.find("--hidden-window"), String::npos) << result.error().message.c_str();
    }

    TEST(ControlSettingsTest, AHiddenWindowRefusesHeadless) {
        const auto result = Resolve({"--control", "--headless", "--hidden-window"});
        ExpectInvalid(result);
        EXPECT_NE(result.error().message.find("--hidden-window"), String::npos) << result.error().message.c_str();
        ExpectInvalid(Resolve({"--hidden-window"}, R"(<root control="true" headless="true"/>)"));
    }

    TEST(ControlSettingsTest, DrawStepsIsOffUntilAskedForAndIsNoTypo) {
        const auto unasked = Resolve({"--control", "--headless", "--manual-clock"});
        ASSERT_TRUE(unasked.has_value());
        EXPECT_FALSE(unasked->drawSteps);

        const auto asked = Resolve({"--control", "--headless", "--manual-clock", "--draw-steps"});
        ASSERT_TRUE(asked.has_value()) << asked.error().message.c_str();
        EXPECT_TRUE(asked->drawSteps);
        EXPECT_TRUE(asked->warnings.empty()) << asked->warnings.front().errorMessage.c_str();
    }

    TEST(ControlSettingsTest, AMistypedBackendFlagIsAWarning) {
        const auto settings = Resolve({"--control", "--hiden-window", "--backnd=vulkan"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_EQ(settings->backend, RenderBackendChoice::Auto);
        EXPECT_FALSE(settings->hiddenWindow);
        ASSERT_EQ(settings->warnings.size(), 2u);
        EXPECT_NE(settings->warnings[0].errorMessage.find("--hidden-window"), String::npos) << settings->warnings[0].errorMessage.c_str();
        EXPECT_NE(settings->warnings[1].errorMessage.find("--backend"), String::npos) << settings->warnings[1].errorMessage.c_str();
    }

    TEST(ControlSettingsTest, TheCommandLineOverridesTheFileFieldByField) {
        const char* config = R"(<root control="true" controlPort="9000" manualClock="true" headless="true"/>)";

        const auto untouched = Resolve({}, config);
        ASSERT_TRUE(untouched.has_value());
        EXPECT_TRUE(untouched->enabled);
        EXPECT_EQ(untouched->port, 9000);
        EXPECT_TRUE(untouched->manualClock);
        EXPECT_TRUE(untouched->headless);

        const auto port = Resolve({"--control-port=9100"}, config);
        ASSERT_TRUE(port.has_value());
        EXPECT_EQ(port->port, 9100);
        EXPECT_TRUE(port->enabled);
        EXPECT_TRUE(port->manualClock);
        EXPECT_TRUE(port->headless);
    }

    TEST(ControlSettingsTest, ABooleanFlagCanSwitchOffWhatTheFileTurnedOn) {
        const auto off = Resolve({"--control=false"}, R"(<root control="true"/>)");
        ASSERT_TRUE(off.has_value());
        EXPECT_FALSE(off->enabled);

        const auto clockOff = Resolve({"--manual-clock=false"}, R"(<root control="true" manualClock="true"/>)");
        ASSERT_TRUE(clockOff.has_value());
        EXPECT_TRUE(clockOff->enabled);
        EXPECT_FALSE(clockOff->manualClock);

        const auto headlessOff = Resolve({"--headless=0"}, R"(<root control="true" headless="true"/>)");
        ASSERT_TRUE(headlessOff.has_value());
        EXPECT_FALSE(headlessOff->headless);
    }

    TEST(ControlSettingsTest, ABooleanFlagThatIsNotABooleanIsAnErrorNamingTheFlag) {
        for (const char* flag : {"--control=maybe", "--control=", "--headless=yes", "--manual-clock=2"}) {
            SCOPED_TRACE(flag);
            const auto result = Resolve({flag});
            ExpectInvalid(result);
            EXPECT_NE(result.error().message.find(String(flag).substr(0, String(flag).find('='))), String::npos) << result.error().message.c_str();
        }
    }

    TEST(ControlSettingsTest, ABadPortFlagIsAnErrorNamingTheFlag) {
        for (const char* flag : {"--control-port=70000", "--control-port=abc", "--control-port"}) {
            SCOPED_TRACE(flag);
            const auto result = Resolve({"--control", flag});
            ExpectInvalid(result);
            EXPECT_NE(result.error().message.find("--control-port"), String::npos) << result.error().message.c_str();
        }
    }

    TEST(ControlSettingsTest, ABareControlFlagIsOn) {
        const auto settings = Resolve({"--control"}, R"(<root control="false"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->enabled);
    }

    TEST(ControlSettingsTest, AnEmptyReplayFileIsAnErrorNamingTheFlag) {
        const auto result = Resolve({"--control", "--manual-clock", "--replay="});
        ExpectInvalid(result);
        EXPECT_NE(result.error().message.find("--replay"), String::npos) << result.error().message.c_str();
    }

    TEST(ControlSettingsTest, AFlagThatOnlyLooksLikeAControlFlagIsIgnored) {
        const auto settings = Resolve({"--control-portal=1"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_FALSE(settings->enabled);
        EXPECT_EQ(settings->port, kDefaultControlPort);
    }

    TEST(ControlSettingsTest, AFlagOfTheGameIsIgnoredAndSilent) {
        const auto settings = Resolve({"--level=2", "--seed=3", "--editor"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->warnings.empty());
    }

    TEST(ControlSettingsTest, AFlagOfTheRunModeIsNoTypoOfAControlFlag) {
        for (const StringView flag : {RunModeArguments::kEditor, RunModeArguments::kPlay}) {
            const auto settings = Resolve({"--control", String(flag)});
            ASSERT_TRUE(settings.has_value());
            EXPECT_TRUE(settings->warnings.empty()) << settings->warnings.front().errorMessage.c_str();
        }
    }

    TEST(ControlSettingsTest, AFieldOfTheFileThatIsNoFlagStaysTheFiles) {
        // `--type` and `--path` are names a game may use: they are not flags of the engine's config
        const auto settings = Resolve({"--type=x", "--path=y", "--mode=Game"}, R"(<root control="false"/>)");
        ASSERT_TRUE(settings.has_value());
        EXPECT_TRUE(settings->warnings.empty());
    }

    TEST(ControlSettingsTest, AMistypedFlagIsAWarningWithAHint) {
        const auto settings = Resolve({"--control", "--contol-port=9001"});
        ASSERT_TRUE(settings.has_value());
        EXPECT_EQ(settings->port, kDefaultControlPort);
        ASSERT_EQ(settings->warnings.size(), 1u);
        EXPECT_NE(settings->warnings[0].errorMessage.find("--control-port"), String::npos) << settings->warnings[0].errorMessage.c_str();
    }

    TEST(ControlSettingsTest, OnlyARunNobodySeesHasAnIdleLimitByDefault) {
        const auto expectLimit = [](const Args& args, uint32_t seconds, const char* configXml = nullptr) {
            const auto settings = Resolve(args, configXml);
            ASSERT_TRUE(settings.has_value()) << settings.error().message.c_str();
            EXPECT_EQ(settings->idleExitSeconds, seconds);
        };
        expectLimit({"--control", "--headless"}, kDefaultIdleExitSeconds);
        expectLimit({}, kDefaultIdleExitSeconds, R"(<root control="true" headless="true"/>)");
        expectLimit({"--control", "--hidden-window"}, kDefaultIdleExitSeconds);
        expectLimit({"--control"}, 0);
        expectLimit({"--control", "--manual-clock"}, 0);
        expectLimit({}, 0);
        expectLimit({"--headless=false"}, 0, R"(<root control="true" headless="true"/>)");
    }

    TEST(ControlSettingsTest, TheIdleExitFlagHoldsOverTheDefaultWhateverTheWindow) {
        for (const Args& run : {Args{"--control", "--headless"}, Args{"--control", "--hidden-window"}, Args{"--control"}}) {
            for (const uint32_t seconds : {0u, 5u}) {
                Args args = run;
                args.push_back(Format("--idle-exit={}", seconds));
                const auto settings = Resolve(args);
                ASSERT_TRUE(settings.has_value()) << settings.error().message.c_str();
                EXPECT_EQ(settings->idleExitSeconds, seconds);
            }
        }
    }

    TEST(ControlSettingsTest, ABadIdleExitFlagIsAnErrorNamingTheFlag) {
        for (const Args& args : {Args{"--idle-exit=5"}, Args{"--idle-exit=0"}, Args{"--control", "--idle-exit"}, Args{"--control", "--idle-exit="}, Args{"--control", "--idle-exit=-1"},
                                 Args{"--control", "--idle-exit=1.5"}, Args{"--control", "--idle-exit=soon"}}) {
            SCOPED_TRACE(args.back().c_str());
            const auto result = Resolve(args);
            ExpectInvalid(result);
            EXPECT_NE(result.error().message.find("--idle-exit"), String::npos) << result.error().message.c_str();
        }
    }

    TEST(ControlSettingsTest, TheMcpServerIsOffUntilAskedForAndNeedsNoControlApi) {
        const auto off = Resolve({"--control"});
        ASSERT_TRUE(off.has_value());
        EXPECT_FALSE(off->mcp);

        const auto on = Resolve({"--mcp"});
        ASSERT_TRUE(on.has_value()) << on.error().message.c_str();
        EXPECT_TRUE(on->mcp);
        EXPECT_FALSE(on->enabled);
        // No port asked for: the application may fall back to a free one
        EXPECT_FALSE(on->mcpPort.has_value());
        EXPECT_TRUE(on->warnings.empty());

        const auto fixed = Resolve({"--mcp", "--mcp-port=0"});
        ASSERT_TRUE(fixed.has_value()) << fixed.error().message.c_str();
        EXPECT_EQ(fixed->mcpPort, Optional<uint16_t>(uint16_t{0}));
    }

    TEST(ControlSettingsTest, ABadMcpPortFlagIsAnErrorNamingTheFlag) {
        for (const Args& args : {Args{"--mcp-port=9001"}, Args{"--mcp", "--mcp-port"}, Args{"--mcp", "--mcp-port="}, Args{"--mcp", "--mcp-port=70000"}, Args{"--mcp", "--mcp-port=any"}}) {
            SCOPED_TRACE(args.back().c_str());
            const auto result = Resolve(args);
            ExpectInvalid(result);
            EXPECT_NE(result.error().message.find("--mcp-port"), String::npos) << result.error().message.c_str();
        }
    }

    TEST(ControlSettingsTest, ABadAttributeOfTheFileStopsBeforeTheFlagsAreRead) {
        const auto result = Resolve({"--control-port=abc"}, R"(<root controlPort="70000"/>)");
        ExpectInvalid(result);
        EXPECT_NE(result.error().message.find("ApplicationConfig: controlPort:"), String::npos) << result.error().message.c_str();
    }

}  // namespace BECore::Tests
