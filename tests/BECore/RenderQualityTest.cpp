#include <BECore/Application/FramePacingSettings.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Time/FrameDemand.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kSceneDistance = 200.0f;
        constexpr uint32_t kSceneResolution = 2048;
        constexpr float kSceneBias = 0.1f;
        constexpr float kSceneSetShadowDistance = 500.0f;

        /// Asks for everything a level can limit
        Scene3D AskingScene() {
            Scene3D scene;
            scene.light.shadow = DirectionalShadow{.resolution = kSceneResolution, .bias = kSceneBias, .cascades = kMaxShadowCascades, .distance = kSceneDistance};
            scene.post.tonemap = Tonemap::Aces;
            scene.post.bloom.strength = 0.5f;
            scene.post.bloom.levels = kMaxBloomLevels;
            scene.post.ldr.fxaa = true;
            scene.post.ldr.grade.strength = 1.0f;
            scene.post.ldr.vignette.strength = 0.5f;
            scene.instanceSets.push_back({.density = 0.8f, .shadowDistance = kSceneSetShadowDistance});
            return scene;
        }

        void ExpectAsAsked(const Scene3D& scene) {
            ASSERT_TRUE(scene.light.shadow.has_value());
            EXPECT_EQ(scene.light.shadow->cascades, kMaxShadowCascades);
            EXPECT_EQ(scene.light.shadow->distance, kSceneDistance);
            EXPECT_EQ(scene.light.shadow->resolution, kSceneResolution);
            EXPECT_EQ(scene.light.shadow->bias, kSceneBias);
            EXPECT_EQ(scene.post.tonemap, Tonemap::Aces);
            EXPECT_EQ(scene.post.bloom.strength, 0.5f);
            EXPECT_EQ(scene.post.bloom.levels, kMaxBloomLevels);
            EXPECT_TRUE(scene.post.ldr.fxaa);
            EXPECT_EQ(scene.post.ldr.grade.strength, 1.0f);
            EXPECT_EQ(scene.post.ldr.vignette.strength, 0.5f);
            ASSERT_EQ(scene.instanceSets.size(), 1u);
            EXPECT_EQ(scene.instanceSets[0].density, 0.8f);
            EXPECT_EQ(scene.instanceSets[0].shadowDistance, kSceneSetShadowDistance);
        }

        /// Limits below everything AskingScene() asks for
        RenderQualityLimits TightLimits() {
            RenderQualityLimits limits;
            limits._shadowCascades = 2;
            limits._shadowDistance = 25.0f;
            limits._shadowResolution = 512;
            limits._bloomLevels = 3;
            limits._fxaa = false;
            limits._grade = false;
            limits._vignette = false;
            limits._instanceDensity = 0.5f;
            return limits;
        }

        RenderQualitySettings ShippedSettings() {
            RenderQualitySettings settings;
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(ReadFile(Path(__FILE__).Parent().Parent().Parent() / "config" / "RenderQualityConfig.xml")));
            settings.Deserialize(deserializer);
            deserializer.FinishLoad();
            EXPECT_FALSE(deserializer.HasErrors());
            return settings;
        }

    }  // namespace

    class RenderQualityTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(RenderQualityTest, TheDefaultLimitsLimitNothing) {
        Scene3D scene = AskingScene();

        ApplyRenderQuality(RenderQualityLimits{}, scene);

        ExpectAsAsked(scene);
    }

    TEST_F(RenderQualityTest, EachLimitLowersWhatTheSceneAsks) {
        const RenderQualityLimits limits = TightLimits();
        Scene3D scene = AskingScene();

        ApplyRenderQuality(limits, scene);

        ASSERT_TRUE(scene.light.shadow.has_value());
        EXPECT_EQ(scene.light.shadow->cascades, 2u);
        EXPECT_EQ(scene.light.shadow->distance, 25.0f);
        EXPECT_EQ(scene.light.shadow->resolution, 512u);
        EXPECT_EQ(scene.light.shadow->bias, kSceneBias) << "with cascades the fit raises the bias itself";
        EXPECT_EQ(scene.post.tonemap, Tonemap::Aces) << "the look is not limited";
        EXPECT_EQ(scene.post.bloom.strength, 0.5f);
        EXPECT_EQ(scene.post.bloom.levels, 3u);
        EXPECT_FALSE(scene.post.ldr.fxaa);
        EXPECT_EQ(scene.post.ldr.grade.strength, 0.0f);
        EXPECT_EQ(scene.post.ldr.vignette.strength, 0.0f);
        EXPECT_EQ(scene.instanceSets[0].density, 0.5f);
        EXPECT_EQ(scene.instanceSets[0].shadowDistance, 25.0f);

        RenderQualityLimits off;
        off._shadows = false;
        off._bloom = false;
        ApplyRenderQuality(off, scene);

        EXPECT_FALSE(scene.light.shadow.has_value());
        EXPECT_EQ(scene.post.bloom.strength, 0.0f);
    }

    TEST_F(RenderQualityTest, ALimitNeverRaisesWhatTheSceneAsks) {
        RenderQualityLimits limits;
        limits._shadowDistance = 1000.0f;
        limits._shadowResolution = 8192;
        limits._instanceDensity = 1.0f;
        Scene3D scene = AskingScene();
        scene.light.shadow->cascades = 1;
        scene.post.bloom.strength = 0.0f;
        scene.post.bloom.levels = 2;
        scene.post.ldr = {};
        scene.instanceSets[0] = {.density = 0.25f, .shadowDistance = 0.0f};

        ApplyRenderQuality(limits, scene);

        EXPECT_EQ(scene.light.shadow->cascades, 1u);
        EXPECT_EQ(scene.light.shadow->distance, kSceneDistance);
        EXPECT_EQ(scene.light.shadow->resolution, kSceneResolution);
        EXPECT_EQ(scene.post.bloom.strength, 0.0f);
        EXPECT_EQ(scene.post.bloom.levels, 2u);
        EXPECT_FALSE(scene.post.ldr.fxaa);
        EXPECT_EQ(scene.post.ldr.vignette.strength, 0.0f);
        EXPECT_EQ(scene.instanceSets[0].density, 0.25f);
        EXPECT_EQ(scene.instanceSets[0].shadowDistance, 0.0f) << "a set that casts none still casts none";

        Scene3D bare;
        ApplyRenderQuality(TightLimits(), bare);
        EXPECT_FALSE(bare.light.shadow.has_value());
    }

    TEST_F(RenderQualityTest, ABoxShadowStaysABoxAndItsBiasFollowsTheTexel) {
        Scene3D scene = AskingScene();
        scene.light.shadow->cascades = 0;

        ApplyRenderQuality(TightLimits(), scene);

        EXPECT_EQ(scene.light.shadow->cascades, 0u);
        EXPECT_EQ(scene.light.shadow->distance, kSceneDistance) << "the box form does not read it";
        EXPECT_EQ(scene.light.shadow->resolution, 512u);
        EXPECT_FLOAT_EQ(scene.light.shadow->bias, kSceneBias * 4.0f);

        RenderQualityLimits zeroCascades;
        zeroCascades._shadowCascades = 0;
        scene = AskingScene();
        ApplyRenderQuality(zeroCascades, scene);
        EXPECT_EQ(scene.light.shadow->cascades, 1u) << "a cascaded shadow does not turn into the box form";
    }

    TEST_F(RenderQualityTest, AShadowTheRendererRefusesStaysRefused) {
        for (const float distance : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -1.0f}) {
            SCOPED_TRACE(distance);
            Scene3D scene = AskingScene();
            scene.light.shadow->distance = distance;
            scene.light.shadow->resolution = 0;

            ApplyRenderQuality(TightLimits(), scene);

            const float limited = scene.light.shadow->distance;
            EXPECT_TRUE(std::isnan(distance) ? std::isnan(limited) : limited == distance);
            EXPECT_EQ(scene.light.shadow->resolution, 0u);
            EXPECT_EQ(scene.light.shadow->bias, kSceneBias);
        }
        RenderQualityLimits belowNearPlane;
        belowNearPlane._shadowDistance = 0.01f;
        Scene3D scene = AskingScene();
        scene.camera.nearPlane = 0.1f;
        ApplyRenderQuality(belowNearPlane, scene);
        EXPECT_EQ(scene.light.shadow->distance, kSceneDistance) << "a limit the renderer would refuse is no limit";
    }

    TEST_F(RenderQualityTest, ADensityThatIsNotANumberIsAWholeSet) {
        Scene3D scene = AskingScene();
        scene.instanceSets[0].density = std::numeric_limits<float>::quiet_NaN();

        ApplyRenderQuality(TightLimits(), scene);

        EXPECT_EQ(scene.instanceSets[0].density, 0.5f);
    }

    TEST_F(RenderQualityTest, EachPlatformHasItsDefaultLevel) {
        RenderQualitySettings settings;
        settings._desktop = QualityLevel::High;
        settings._android = QualityLevel::Low;
        settings._ios = QualityLevel::Medium;
        settings._web = QualityLevel::Low;

        EXPECT_EQ(settings.DefaultLevel(RenderPlatform::Desktop), QualityLevel::High);
        EXPECT_EQ(settings.DefaultLevel(RenderPlatform::Android), QualityLevel::Low);
        EXPECT_EQ(settings.DefaultLevel(RenderPlatform::Ios), QualityLevel::Medium);
        EXPECT_EQ(settings.DefaultLevel(RenderPlatform::Web), QualityLevel::Low);
    }

    TEST_F(RenderQualityTest, TheShippedConfigKeepsTheDesktopPictureAndLightensTheOtherPlatforms) {
        const RenderQualitySettings settings = ShippedSettings();

        EXPECT_EQ(settings.DefaultLevel(RenderPlatform::Desktop), QualityLevel::High);
        EXPECT_EQ(settings.DefaultLevel(RenderPlatform::Android), QualityLevel::Medium);
        EXPECT_EQ(settings.DefaultLevel(RenderPlatform::Ios), QualityLevel::Medium);
        EXPECT_EQ(settings.DefaultLevel(RenderPlatform::Web), QualityLevel::Medium);
        Scene3D scene = AskingScene();
        ApplyRenderQuality(settings.LimitsOf(QualityLevel::High), scene);
        ExpectAsAsked(scene);
        ApplyRenderQuality(settings.LimitsOf(QualityLevel::Low), scene);
        EXPECT_EQ(scene.light.shadow->cascades, 1u);
        EXPECT_FALSE(scene.post.ldr.fxaa);
    }

    TEST_F(RenderQualityTest, AChangeOfTheLevelAsksForAFrame) {
        FrameDemand& demand = CoreManager::GetFrameDemand();
        demand.Reset();
        demand.Configure({.mode = FramePacingMode::OnDemand});
        const FrameDemand::Clock::time_point now{};
        for (int i = 0; i <= FrameDemand::kSettleFrames; ++i) {
            demand.BeginFrame(now);
            demand.EndFrame();
        }
        RenderQualitySettings settings;
        settings._low._bloom = false;
        RenderQuality quality;
        quality.Initialize(std::move(settings));
        ASSERT_EQ(quality.GetLevel(), quality.GetDefaultLevel());

        quality.SetLevel(quality.GetLevel());
        EXPECT_EQ(demand.Plan(now, {}).kind, FramePlanKind::Sleep);
        quality.SetLevel(QualityLevel::Low);
        EXPECT_EQ(demand.Plan(now, {}).kind, FramePlanKind::Frame);
        EXPECT_FALSE(quality.GetLimits()._bloom) << "the limits are those of the current level";
        demand.Reset();
    }

    TEST_F(RenderQualityTest, ALevelIsFoundByTheNameItGives) {
        for (const QualityLevel level : EnumUtils<QualityLevel>::Values()) {
            EXPECT_EQ(FindQualityLevel(QualityLevelName(level).ToStringView()), level);
        }
        EXPECT_EQ(QualityLevelName(QualityLevel::Medium), "medium"_intern);
        EXPECT_FALSE(FindQualityLevel("Medium").has_value());
        EXPECT_FALSE(FindQualityLevel("").has_value());
    }

}  // namespace BECore::Tests
