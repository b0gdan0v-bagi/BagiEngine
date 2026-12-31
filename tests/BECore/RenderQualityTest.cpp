#include <BECore/Application/FramePacingSettings.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/MotionBlur.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Renderer/Render3D/RenderQualityControl.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/DirectionalLightComponent.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Time/FrameDemand.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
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
        constexpr float kSceneRenderScale = 0.9f;
        constexpr uint32_t kSceneAnisotropy = 16;
        constexpr float kSceneAperture = 0.5f;

        // Asks for more than the shipped `low` allows; the {} is the model of the field
        constexpr const char* kAskingSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Space"><nodes>
    <node name="Eye"><components>
      <component type="TransformComponent" y="1" z="6"/>
      <component type="Camera3DComponent" tonemap="Aces" bloomStrength="0.5" bloomLevels="8" fxaa="true" anisotropy="8" ambientOcclusionStrength="0.5" ambientOcclusionQuality="High" dofAperture="0.5" taa="true" motionBlurStrength="1" screenReflectionStrength="1"/>
    </components></node>
    <node name="Sun"><components>
      <component type="TransformComponent"/>
      <component type="DirectionalLightComponent" castShadow="true" shadowCascades="4" shadowDistance="200" shadowResolution="2048"/>
    </components></node>
    <node name="Field"><components>
      <component type="TransformComponent"/>
      <component type="ModelScatterComponent" shadowDistance="500" flatSize="0">
        <models><item model="{}"/></models>
        <places><item><position x="1"/></item></places>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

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
            scene.renderScale = kSceneRenderScale;
            scene.anisotropy = kSceneAnisotropy;
            scene.ambientOcclusion = {.strength = 0.5f, .quality = AmbientOcclusionQuality::High};
            scene.post.depthOfField.aperture = kSceneAperture;
            scene.post.taa.enabled = true;
            scene.post.motionBlur.strength = 1.0f;
            scene.screenReflections.strength = 1.0f;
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
            EXPECT_EQ(scene.renderScale, kSceneRenderScale);
            EXPECT_EQ(scene.anisotropy, kSceneAnisotropy);
            EXPECT_EQ(scene.ambientOcclusion.strength, 0.5f);
            EXPECT_EQ(scene.ambientOcclusion.quality, AmbientOcclusionQuality::High);
            EXPECT_EQ(scene.post.depthOfField.aperture, kSceneAperture);
            EXPECT_TRUE(scene.post.taa.enabled);
            EXPECT_EQ(scene.post.motionBlur.strength, 1.0f);
            EXPECT_EQ(scene.screenReflections.strength, 1.0f);
            EXPECT_TRUE(scene.fullTerrainDetiling);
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
            limits._renderScale = 0.5f;
            limits._anisotropy = 4;
            limits._ambientOcclusionQuality = AmbientOcclusionQuality::Low;
            limits._depthOfField = false;
            limits._temporalAa = false;
            limits._motionBlur = false;
            limits._screenReflections = false;
            limits._fullTerrainDetiling = false;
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
        EXPECT_EQ(scene.renderScale, 0.5f);
        EXPECT_EQ(scene.anisotropy, 4u);
        EXPECT_EQ(scene.ambientOcclusion.strength, 0.5f);
        EXPECT_EQ(scene.ambientOcclusion.quality, AmbientOcclusionQuality::Low);
        EXPECT_EQ(scene.post.depthOfField.aperture, 0.0f);
        EXPECT_FALSE(scene.post.taa.enabled);
        EXPECT_FALSE(IsMotionBlurOn(scene.post.motionBlur));
        EXPECT_FALSE(IsScreenReflectionOn(scene.screenReflections));
        EXPECT_FALSE(scene.fullTerrainDetiling);

        RenderQualityLimits off;
        off._shadows = false;
        off._bloom = false;
        off._ambientOcclusion = false;
        ApplyRenderQuality(off, scene);

        EXPECT_EQ(AmbientOcclusionStrengthOf(scene.ambientOcclusion), 0.0f);

        EXPECT_FALSE(scene.light.shadow.has_value());
        EXPECT_EQ(scene.post.bloom.strength, 0.0f);
    }

    TEST_F(RenderQualityTest, ALimitNeverRaisesWhatTheSceneAsks) {
        RenderQualityLimits limits;
        limits._shadowDistance = 1000.0f;
        limits._shadowResolution = 8192;
        limits._instanceDensity = 1.0f;
        limits._renderScale = 0.8f;
        limits._anisotropy = 8;
        Scene3D scene = AskingScene();
        scene.renderScale = 0.25f;
        scene.anisotropy = 2;
        scene.light.shadow->cascades = 1;
        scene.post.bloom.strength = 0.0f;
        scene.post.bloom.levels = 2;
        scene.post.ldr = {};
        scene.instanceSets[0] = {.density = 0.25f, .shadowDistance = 0.0f};
        scene.ambientOcclusion = {.quality = AmbientOcclusionQuality::Low};
        scene.fullTerrainDetiling = false;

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
        EXPECT_EQ(scene.renderScale, 0.25f);
        EXPECT_EQ(scene.anisotropy, 2u);
        EXPECT_EQ(scene.ambientOcclusion.strength, 0.0f);
        EXPECT_EQ(scene.ambientOcclusion.quality, AmbientOcclusionQuality::Low);
        EXPECT_FALSE(scene.fullTerrainDetiling);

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

    TEST_F(RenderQualityTest, ASetThatAsksNotToBeThinnedKeepsItsDensityAndStillShortensItsShadow) {
        Scene3D scene;
        scene.instanceSets.push_back({.density = 0.8f, .shadowDistance = 500.0f, .thinByQuality = false});

        ApplyRenderQuality(TightLimits(), scene);

        EXPECT_EQ(scene.instanceSets[0].density, 0.8f);
        EXPECT_EQ(scene.instanceSets[0].shadowDistance, TightLimits()._shadowDistance);
    }

    TEST_F(RenderQualityTest, ADensityThatIsNotANumberIsAWholeSet) {
        Scene3D scene = AskingScene();
        scene.instanceSets[0].density = std::numeric_limits<float>::quiet_NaN();

        ApplyRenderQuality(TightLimits(), scene);

        EXPECT_EQ(scene.instanceSets[0].density, 0.5f);
    }

    TEST_F(RenderQualityTest, ARenderScaleTheRendererDrawsWholeIsLimitedAsTheWholeSize) {
        for (const float asked : {std::numeric_limits<float>::quiet_NaN(), 0.0f, -1.0f, 2.0f}) {
            SCOPED_TRACE(asked);
            Scene3D scene;
            scene.renderScale = asked;

            ApplyRenderQuality(TightLimits(), scene);

            EXPECT_EQ(scene.renderScale, 0.5f);
        }
        RenderQualityLimits none;
        none._renderScale = 0.0f;
        Scene3D scene = AskingScene();
        ApplyRenderQuality(none, scene);
        EXPECT_EQ(scene.renderScale, kSceneRenderScale) << "a limit of 0 limits nothing";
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
        EXPECT_LT(scene.renderScale, kSceneRenderScale);
        EXPECT_EQ(AmbientOcclusionStrengthOf(scene.ambientOcclusion), 0.0f);
        EXPECT_FALSE(scene.post.taa.enabled);
        EXPECT_FALSE(IsMotionBlurOn(scene.post.motionBlur));
        EXPECT_FALSE(IsScreenReflectionOn(scene.screenReflections));

        Scene3D phone = AskingScene();
        ApplyRenderQuality(settings.LimitsOf(QualityLevel::Medium), phone);
        EXPECT_EQ(phone.ambientOcclusion.strength, 0.5f);
        EXPECT_EQ(phone.ambientOcclusion.quality, AmbientOcclusionQuality::Low);
        EXPECT_TRUE(phone.post.taa.enabled);
        EXPECT_TRUE(IsMotionBlurOn(phone.post.motionBlur));
        EXPECT_FALSE(IsScreenReflectionOn(phone.screenReflections));
        EXPECT_EQ(scene.post.depthOfField.aperture, 0.0f);
        EXPECT_FALSE(scene.fullTerrainDetiling);
        Scene3D medium = AskingScene();
        ApplyRenderQuality(settings.LimitsOf(QualityLevel::Medium), medium);
        EXPECT_FALSE(medium.fullTerrainDetiling);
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

    TEST_F(RenderQualityTest, TheControlApiReadsAndSetsTheLevel) {
        RenderQualitySettings settings;
        settings._desktop = settings._android = settings._ios = settings._web = QualityLevel::Medium;
        settings._low._fxaa = false;
        RenderQuality quality;
        quality.Initialize(std::move(settings));
        ControlService service;
        RegisterRenderQualityControl(service, quality);

        ControlReply reply = CallControlText(service, 1, "render_quality_set", R"({"level":"low"})");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorCode().c_str();
        EXPECT_EQ(quality.GetLevel(), QualityLevel::Low);
        reply = CallControlText(service, 2, "render_quality_state");
        const JsonView state = reply.Result();
        ASSERT_TRUE(state.IsObject()) << reply.ErrorCode().c_str();
        EXPECT_EQ(StringOf(state, "level"), "low");
        EXPECT_EQ(StringOf(state, "default"), "medium");
        EXPECT_EQ(BoolOf(MemberOf(state, "limits"), "fxaa"), Optional<bool>(false));

        for (const char* refused : {"", R"({"level":"Low"})", R"({"level":"ultra"})", R"({"level":2})"}) {
            EXPECT_EQ(CallControlText(service, 3, "render_quality_set", refused).ErrorCode(), "invalid_params") << refused;
            EXPECT_EQ(quality.GetLevel(), QualityLevel::Low) << refused;
        }
    }

    TEST_F(RenderQualityTest, APreviewDrawsWithoutChangingTheAppsLevel) {
        RenderQualitySettings settings;
        settings._low._fxaa = false;
        RenderQuality quality;
        quality.Initialize(std::move(settings));

        quality.SetPreview(QualityLevel::Low);
        EXPECT_EQ(quality.GetLevel(), QualityLevel::High);
        EXPECT_EQ(quality.GetShownLevel(), QualityLevel::Low);
        EXPECT_FALSE(quality.GetLimits()._fxaa);

        quality.SetLevel(QualityLevel::Medium);
        EXPECT_EQ(quality.GetPreview(), Optional<QualityLevel>(QualityLevel::Low)) << "the app's choice does not end a preview";
        EXPECT_FALSE(quality.GetLimits()._fxaa);

        quality.SetPreview(std::nullopt);
        EXPECT_EQ(quality.GetShownLevel(), QualityLevel::Medium);
        EXPECT_TRUE(quality.GetLimits()._fxaa);
    }

    TEST_F(RenderQualityTest, TheControlApiPreviewsALevelOrThatOfAPlatform) {
        RenderQualitySettings settings;
        settings._android = QualityLevel::Low;
        settings._ios = QualityLevel::Medium;
        settings._low._fxaa = false;
        RenderQuality quality;
        quality.Initialize(std::move(settings));
        ControlService service;
        RegisterRenderQualityControl(service, quality);

        ControlReply reply = CallControlText(service, 1, "render_quality_preview");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorCode().c_str();
        EXPECT_FALSE(quality.GetPreview().has_value()) << "a call with no member reads";
        EXPECT_FALSE(reply.Result().Find("preview").has_value());
        EXPECT_EQ(StringOf(MemberOf(reply.Result(), "platforms"), "android"), "low");
        EXPECT_EQ(StringOf(MemberOf(reply.Result(), "platforms"), "ios"), "medium");

        reply = CallControlText(service, 2, "render_quality_preview", R"({"platform":"android"})");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorCode().c_str();
        EXPECT_EQ(StringOf(reply.Result(), "preview"), "low");
        EXPECT_EQ(StringOf(reply.Result(), "level"), "high");
        EXPECT_EQ(BoolOf(MemberOf(reply.Result(), "limits"), "fxaa"), Optional<bool>(false));

        for (const char* refused : {R"({"level":"ultra"})", R"({"level":2})", R"({"platform":"switch"})", R"({"level":"off","platform":"web"})", R"({"platforms":"web"})"}) {
            EXPECT_EQ(CallControlText(service, 3, "render_quality_preview", refused).ErrorCode(), "invalid_params") << refused;
            EXPECT_EQ(quality.GetPreview(), Optional<QualityLevel>(QualityLevel::Low)) << refused;
        }

        reply = CallControlText(service, 4, "render_quality_preview", R"({"level":"off"})");
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorCode().c_str();
        EXPECT_FALSE(quality.GetPreview().has_value());
        EXPECT_FALSE(reply.Result().Find("preview").has_value());
    }

    /// A loaded scene under the running level of CoreManager
    class RenderQualitySceneTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            _levelBefore = CoreManager::GetRenderQuality().GetLevel();
            _renderer = New<RecordingRenderer>();
            _renderer->SetGpuDevice(New<RecordingGpuDevice>());
            CoreManager::GetRendererManager().SetRenderer(_renderer);

            GlbBuilder builder;
            const uint32_t triangle = builder.Accessor<float>("VEC3", {-0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
            const Vector<uint8_t> file = builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}}],"nodes":[{{"mesh":0}}])", triangle));
            const String model = _folder.Write("triangle.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(Format(kAskingSceneXml, model).c_str()));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        void TearDown() override {
            CoreManager::GetRenderQuality().SetLevel(_levelBefore);
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetFrameDemand().Reset();
        }

        template <typename TComponent>
        const TComponent& Component(StringView node) const {
            SceneNode& root = _manager->GetSceneByName("Space"_intern)->GetRootNode();
            return Require(Require(FindNodeBelow(root, node)).GetComponent<TComponent>());
        }

        const Scene3D& FillAt(QualityLevel level) {
            CoreManager::GetRenderQuality().SetLevel(level);
            SceneSpatialSystem& system = *_manager->GetSceneByName("Space"_intern)->FindSystem<SceneSpatialSystem>();
            EXPECT_TRUE(system.Fill(*_renderer));
            return system.GetFilledScene();
        }

        TestTempFolder _folder{"render_quality"};
        ScopedContentMount _content{_folder.Root()};
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
        QualityLevel _levelBefore = QualityLevel::High;
    };

    TEST_F(RenderQualitySceneTest, TheRunningLevelLimitsTheFilledPictureAndNotTheComponents) {
        const Scene3D& low = FillAt(QualityLevel::Low);
        const RenderQualityLimits& limits = CoreManager::GetRenderQuality().GetLimits();
        ASSERT_TRUE(low.light.shadow.has_value());
        EXPECT_EQ(low.light.shadow->cascades, limits._shadowCascades);
        EXPECT_EQ(low.light.shadow->distance, limits._shadowDistance);
        EXPECT_EQ(low.light.shadow->resolution, limits._shadowResolution);
        EXPECT_EQ(low.post.bloom.strength, 0.0f);
        EXPECT_FALSE(low.post.ldr.fxaa);
        ASSERT_EQ(low.instanceSets.size(), 1u);
        EXPECT_EQ(low.instanceSets[0].density, limits._instanceDensity);
        EXPECT_EQ(low.instanceSets[0].shadowDistance, limits._shadowDistance);
        EXPECT_LT(low.renderScale, 1.0f);
        EXPECT_EQ(low.renderScale, limits._renderScale);
        EXPECT_EQ(low.anisotropy, limits._anisotropy);
        EXPECT_EQ(AmbientOcclusionStrengthOf(low.ambientOcclusion), 0.0f);
        EXPECT_EQ(low.post.depthOfField.aperture, 0.0f);
        EXPECT_FALSE(low.post.taa.enabled);
        EXPECT_FALSE(IsMotionBlurOn(low.post.motionBlur));
        EXPECT_FALSE(IsScreenReflectionOn(low.screenReflections));
        EXPECT_FALSE(low.fullTerrainDetiling);

        const DirectionalLightComponent& sun = Component<DirectionalLightComponent>("Sun");
        EXPECT_EQ(sun._shadowCascades, 4u);
        EXPECT_EQ(sun._shadowDistance, 200.0f);
        EXPECT_EQ(sun._shadowResolution, 2048u);
        EXPECT_TRUE(Component<Camera3DComponent>("Eye")._fxaa);
        EXPECT_EQ(Component<Camera3DComponent>("Eye")._bloomStrength, 0.5f);
        EXPECT_EQ(Component<Camera3DComponent>("Eye")._ambientOcclusionStrength, 0.5f);
        EXPECT_EQ(Component<ModelScatterComponent>("Field")._density, 1.0f);
        EXPECT_EQ(Component<ModelScatterComponent>("Field")._shadowDistance, 500.0f);

        // The field's own choice, read at each fill
        ModelScatterComponent& field = const_cast<ModelScatterComponent&>(Component<ModelScatterComponent>("Field"));
        field._thinByQuality = false;
        EXPECT_EQ(FillAt(QualityLevel::Low).instanceSets[0].density, 1.0f);
        field._thinByQuality = true;
        EXPECT_EQ(FillAt(QualityLevel::Low).instanceSets[0].density, limits._instanceDensity);

        const Scene3D& high = FillAt(QualityLevel::High);
        ASSERT_TRUE(high.light.shadow.has_value());
        EXPECT_EQ(high.light.shadow->cascades, 4u);
        EXPECT_EQ(high.light.shadow->distance, 200.0f);
        EXPECT_EQ(high.light.shadow->resolution, 2048u);
        EXPECT_EQ(high.post.bloom.strength, 0.5f);
        EXPECT_EQ(high.post.bloom.levels, 8u);
        EXPECT_TRUE(high.post.ldr.fxaa);
        ASSERT_EQ(high.instanceSets.size(), 1u);
        EXPECT_EQ(high.instanceSets[0].density, 1.0f);
        EXPECT_EQ(high.instanceSets[0].shadowDistance, 500.0f);
        EXPECT_EQ(high.renderScale, 1.0f);
        EXPECT_EQ(high.anisotropy, 8u);
        EXPECT_EQ(high.ambientOcclusion.strength, 0.5f);
        EXPECT_EQ(high.ambientOcclusion.quality, AmbientOcclusionQuality::High);
        EXPECT_EQ(high.post.depthOfField.aperture, 0.5f);
        EXPECT_TRUE(high.post.taa.enabled);
        EXPECT_EQ(high.screenReflections.strength, 1.0f);
        EXPECT_TRUE(high.fullTerrainDetiling) << "the scene is reused from fill to fill";
    }

    TEST_F(RenderQualityTest, ANullLevelOrPlatformOfAPreviewIsOneLeftOut) {
        RenderQuality quality;
        quality.Initialize(RenderQualitySettings{});
        ControlService service;
        RegisterRenderQualityControl(service, quality);

        for (const StringView params : {R"({"level":"low","platform":null})", R"({"level":null,"platform":"android"})", R"({"level":null,"platform":null})"}) {
            const ControlReply reply = CallControlText(service, 1, "render_quality_preview", params);
            EXPECT_TRUE(reply.IsOk()) << String(params).c_str() << ": " << reply.ErrorMessage().c_str();
        }
    }

}  // namespace BECore::Tests
