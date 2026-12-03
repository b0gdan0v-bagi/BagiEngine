#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Application/FramePacingSettings.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        ApplicationConfigLoad Load(StringView xml) {
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(xml)) << xml.data();
            return LoadApplicationConfig(deserializer);
        }

        std::expected<FramePacingMode, String> Requested(FramePacingMode fileMode, const String& argument) {
            const Vector<String> args{"--game", argument};
            return RequestedFramePacing(fileMode, args);
        }

    }  // namespace

    TEST(FramePacingSettingsTest, WithoutTheElementEveryIterationIsAFrame) {
        const auto load = Load(R"(<root/>)");

        const FramePacingParams params = MakeFramePacingParams(load.config._framePacing);

        EXPECT_TRUE(load.errors.empty());
        EXPECT_EQ(params.mode, FramePacingMode::Always) << "rendering on demand is opt-in";
        EXPECT_DOUBLE_EQ(params.decorativeInterval, FramePacingParams::kDefaultDecorativeInterval);
        EXPECT_DOUBLE_EQ(params.idleSeconds, FramePacingParams::kDefaultIdleSeconds);
        EXPECT_FALSE(params.lowPower);
    }

    TEST(FramePacingSettingsTest, TheElementSetsTheParametersOfTheDemand) {
        const auto load = Load(R"(<root><framePacing mode="OnDemand" decorativeFps="20" decorativeIdleSeconds="0" lowPower="true"/></root>)");

        const FramePacingParams params = MakeFramePacingParams(load.config._framePacing);

        EXPECT_TRUE(load.errors.empty());
        EXPECT_EQ(params.mode, FramePacingMode::OnDemand);
        EXPECT_DOUBLE_EQ(params.decorativeInterval, 0.05);
        EXPECT_DOUBLE_EQ(params.idleSeconds, 0.0);
        EXPECT_TRUE(params.lowPower);
    }

    TEST(FramePacingSettingsTest, ABadValueKeepsItsDefaultAndIsReported) {
        for (const char* xml :
             {R"(<root><framePacing mode="Sometimes"/></root>)", R"(<root><framePacing decorativeFps="fast"/></root>)", R"(<root><framePacing decorativeFps="0"/></root>)",
              R"(<root><framePacing decorativeFps="-30"/></root>)", R"(<root><framePacing decorativeIdleSeconds="soon"/></root>)", R"(<root><framePacing lowPower="maybe"/></root>)"}) {
            SCOPED_TRACE(xml);
            const auto load = Load(xml);

            const FramePacingParams params = MakeFramePacingParams(load.config._framePacing);

            ASSERT_EQ(load.errors.size(), 1u);
            EXPECT_NE(load.errors[0].path.find("framePacing"), String::npos) << load.errors[0].path.c_str();
            EXPECT_EQ(params.mode, FramePacingMode::Always);
            EXPECT_DOUBLE_EQ(params.decorativeInterval, FramePacingParams::kDefaultDecorativeInterval);
            EXPECT_DOUBLE_EQ(params.idleSeconds, FramePacingParams::kDefaultIdleSeconds);
            EXPECT_FALSE(params.lowPower);
        }
    }

    TEST(FramePacingSettingsTest, TheFlagOverridesTheModeOfTheFile) {
        EXPECT_EQ(Requested(FramePacingMode::Always, "--frames=on-demand"), FramePacingMode::OnDemand);
        EXPECT_EQ(Requested(FramePacingMode::OnDemand, "--frames=always"), FramePacingMode::Always);
        EXPECT_EQ(Requested(FramePacingMode::OnDemand, "--framesPerSecond=1"), FramePacingMode::OnDemand) << "another flag";
    }

    TEST(FramePacingSettingsTest, AnotherValueOfTheFlagIsRefused) {
        for (const char* argument : {"--frames", "--frames=", "--frames=OnDemand", "--frames=never"}) {
            const auto requested = Requested(FramePacingMode::Always, argument);

            ASSERT_FALSE(requested.has_value()) << argument;
            EXPECT_NE(requested.error().find("--frames"), String::npos) << requested.error().c_str();
        }
    }

}  // namespace BECore::Tests
