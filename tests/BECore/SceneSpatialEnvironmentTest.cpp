#include <BECore/ContentValidateFixture.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/AnimationPlayerComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Scene/Spatial/EnvironmentComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/EnvironmentFiles.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Events/RenderEvents.h>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-5f;

        /// A camera, a box to draw and the environment nodes of a case; the paths are in the temporary folder of the fixture
        class SceneSpatialEnvironmentTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _renderer = New<RecordingRenderer>();
                CoreManager::GetRendererManager().SetRenderer(_renderer);
                _renderer->SetGpuDevice(New<RecordingGpuDevice>());
                _skyA = MakeSource("a.hdr", true);
                _skyB = MakeSource("b.hdr", true);
                _skyMissing = MakeSource("missing.hdr", false);
                const String xml = Format(R"(
<SceneManager><scenes><scene type="Scene" name="Space"><nodes>
  <node name="Eye"><components><component type="Camera3DComponent"/></components></node>
  <node name="Box"><components><component type="MeshRendererComponent"/></components></node>
  <node name="First"><components>
    <component type="EnvironmentComponent" environment="{}" intensity="2" yawDegrees="90" showSky="false" skyIntensity="3"
               fogEnabled="true" fogDensity="0.5" fogHeightFalloff="0.25" fogBaseHeight="-1" fogStartDistance="4"><fogColor r="10" g="20" b="30" a="255"/></component>
  </components></node>
  <node name="Second"><components><component type="EnvironmentComponent" environment="{}"/></components></node>
</nodes></scene></scenes></SceneManager>)",
                                          _skyA.ToStringView(), _skyB.ToStringView());
                LoadScene(xml);
                _first = Node("First").GetComponent<EnvironmentComponent>();
                _second = Node("Second").GetComponent<EnvironmentComponent>();
                ASSERT_NE(_first, nullptr);
                ASSERT_NE(_second, nullptr);
            }

            /// Replaces the scene of the case by the one of @p xml, named "Space"
            void LoadScene(StringView xml) {
                _manager.Reset();
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(xml));
                _manager = LoadTestScenes(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Space"_intern);
                ASSERT_NE(_scene, nullptr);
                _system = _scene->FindSystem<SceneSpatialSystem>();
                ASSERT_NE(_system, nullptr);
            }

            void TearDown() override {
                _manager.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
            }

            /// The virtual path of an image in the folder; with @p cooked its `.env` exists
            PoolString MakeSource(const char* name, bool cooked) {
                const String path = _folder.PathOf(name);
                if (cooked) {
                    const Vector<uint8_t> file = MakeEnvironmentFileBytes();
                    WriteFile(Path(path + ".env"), StringView(reinterpret_cast<const char*>(file.data()), file.size()));
                }
                return PoolString::Intern(path);
            }

            SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            bool Fill() {
                return _system->Fill(*_renderer);
            }

            const Scene3D& Filled() const {
                return _system->GetFilledScene();
            }

            IntrusivePtr<RecordingRenderer> _renderer;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            SceneSpatialSystem* _system = nullptr;
            IntrusivePtr<EnvironmentComponent> _first;
            IntrusivePtr<EnvironmentComponent> _second;
            PoolString _skyA;
            PoolString _skyB;
            PoolString _skyMissing;
            TestTempFolder _folder{"SceneSpatialEnvironment"};
            ScopedContentMount _content{_folder.Root()};
        };

    }  // namespace

    TEST_F(SceneSpatialEnvironmentTest, TheFirstShownComponentFillsTheEnvironmentAndTheFogOfTheScene) {
        ASSERT_TRUE(Fill());

        ASSERT_TRUE(Filled().environment.has_value());
        const Environment3D& environment = *Filled().environment;
        EXPECT_NE(environment.specular, nullptr);
        EXPECT_EQ(environment.levelCount, kEnvironmentFileLevels);
        EXPECT_EQ(environment.intensity, 2.0f);
        EXPECT_NEAR(environment.yawRadians, std::numbers::pi_v<float> / 2.0f, kTolerance) << "the field is in degrees";
        EXPECT_FALSE(environment.showSky);
        EXPECT_EQ(environment.skyIntensity, 3.0f);
        const Fog3D& fog = Filled().fog;
        EXPECT_EQ(fog.color.r, 10);
        EXPECT_EQ(fog.color.g, 20);
        EXPECT_EQ(fog.color.b, 30);
        EXPECT_EQ(fog.density, 0.5f);
        EXPECT_EQ(fog.heightFalloff, 0.25f);
        EXPECT_EQ(fog.baseHeight, -1.0f);
        EXPECT_EQ(fog.startDistance, 4.0f);
        EXPECT_EQ(_renderer->texturesCreated, 1u) << "the second component was never loaded";
    }

    TEST_F(SceneSpatialEnvironmentTest, WithTheFirstDisabledOrHiddenTheNextOneCountsAndWithNoneTheDefaultsStay) {
        _first->SetEnabled(false);
        ASSERT_TRUE(Fill());
        ASSERT_TRUE(Filled().environment.has_value());
        EXPECT_EQ(Filled().environment->intensity, 1.0f) << "the second component's own field";
        EXPECT_EQ(Filled().fog.density, 0.0f) << "its fog is off";

        Node("First").SetVisible(false);
        _first->SetEnabled(true);
        ASSERT_TRUE(Fill());
        EXPECT_EQ(Filled().environment->intensity, 1.0f) << "a hidden node takes no part";

        _second->SetEnabled(false);
        ASSERT_TRUE(Fill());
        EXPECT_FALSE(Filled().environment.has_value());
        EXPECT_EQ(Filled().fog.density, Fog3D{}.density);
    }

    TEST_F(SceneSpatialEnvironmentTest, ARemovedComponentLeavesThePicture) {
        Node("First").RemoveComponent("EnvironmentComponent"_intern);
        ASSERT_TRUE(Fill());
        ASSERT_TRUE(Filled().environment.has_value());
        EXPECT_EQ(Filled().environment->intensity, 1.0f) << "the second component's own field";

        Node("Second").RemoveComponent("EnvironmentComponent"_intern);
        ASSERT_TRUE(Fill());
        EXPECT_FALSE(Filled().environment.has_value());
    }

    TEST_F(SceneSpatialEnvironmentTest, AnEditOfTheFieldsShowsInTheNextFillWithoutAReloadAndANewPathLoadsOnce) {
        ASSERT_TRUE(Fill());
        ASSERT_TRUE(Fill());
        EXPECT_EQ(_renderer->texturesCreated, 1u) << "the same path loads once over many frames";

        _first->_intensity = 0.5f;
        _first->_showSky = true;
        _first->_skyIntensity = 0.25f;
        _first->_fogDensity = 0.125f;
        _first->_fogEnabled = false;
        ASSERT_TRUE(Fill());
        EXPECT_EQ(Filled().environment->intensity, 0.5f);
        EXPECT_TRUE(Filled().environment->showSky);
        EXPECT_EQ(Filled().environment->skyIntensity, 0.25f);
        EXPECT_EQ(Filled().fog.density, 0.0f) << "a disabled fog has no density";
        _first->_fogEnabled = true;
        ASSERT_TRUE(Fill());
        EXPECT_EQ(Filled().fog.density, 0.125f);
        EXPECT_EQ(_renderer->texturesCreated, 1u);

        const IntrusivePtr<ITexture> before = Filled().environment->specular;  // held, so that the next texture cannot take its address
        _first->_environment = _skyB;
        ASSERT_TRUE(Fill());
        ASSERT_TRUE(Filled().environment.has_value());
        EXPECT_NE(Filled().environment->specular, before);
        EXPECT_EQ(_renderer->texturesCreated, 2u);
        EXPECT_GE(_renderer->waitIdleCalls, 1u) << "the old texture is let go after the GPU is idle";

        _first->_environment = {};
        ASSERT_TRUE(Fill());
        EXPECT_FALSE(Filled().environment.has_value());
        EXPECT_EQ(Filled().fog.density, 0.125f) << "the fog works with no image";
    }

    TEST_F(SceneSpatialEnvironmentTest, HidingEveryEnvironmentNodeAndShowingOneAgainKeepsTheLoadedTexture) {
        ASSERT_TRUE(Fill());
        const IntrusivePtr<ITexture> loaded = Require(Filled().environment).specular;
        const uint32_t waits = _renderer->waitIdleCalls;

        Node("First").SetVisible(false);
        Node("Second").SetVisible(false);
        ASSERT_TRUE(Fill());
        EXPECT_FALSE(Filled().environment.has_value());

        Node("First").SetVisible(true);
        ASSERT_TRUE(Fill());
        EXPECT_EQ(Require(Filled().environment).specular, loaded);
        EXPECT_EQ(_renderer->texturesCreated, 1u);
        EXPECT_EQ(_renderer->waitIdleCalls, waits);
    }

    TEST_F(SceneSpatialEnvironmentTest, AMissingCookedFileIsOneErrorTheFlatAmbientAndTheFogStillApplies) {
        _first->_environment = _skyMissing;
        LogRecorder log;

        ASSERT_TRUE(Fill());
        ASSERT_TRUE(Fill());
        LogEvent::Flush();

        EXPECT_FALSE(Filled().environment.has_value());
        EXPECT_EQ(Filled().fog.density, 0.5f);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Space", "missing.hdr.env", "BagiTextureCook", "flat ambient"}), 1u);

        MakeSource("missing.hdr", true);
        ASSERT_TRUE(Fill());
        EXPECT_FALSE(Filled().environment.has_value()) << "no retry until the path changes";

        _first->_environment = _skyA;
        ASSERT_TRUE(Fill());
        _first->_environment = _skyMissing;
        ASSERT_TRUE(Fill());
        EXPECT_TRUE(Filled().environment.has_value()) << "the path changed, and the file exists now";
    }

    TEST_F(SceneSpatialEnvironmentTest, ADeviceResetDropsTheTextureAndTheNextFrameLoadsItAgain) {
        ASSERT_TRUE(Fill());
        ASSERT_TRUE(Filled().environment.has_value());

        RenderEvents::DeviceResetEvent::Emit(true);
        EXPECT_TRUE(Filled().environment.has_value()) << "the pictures of the targets alone touch nothing of it";

        RenderEvents::DeviceResetEvent::Emit(false);
        EXPECT_FALSE(Filled().environment.has_value());

        _renderer->SetGpuDevice(New<RecordingGpuDevice>());
        ASSERT_TRUE(Fill());
        EXPECT_TRUE(Filled().environment.has_value());
        EXPECT_EQ(_renderer->texturesCreated, 2u);
    }

    TEST_F(SceneSpatialEnvironmentTest, ARendererWithNoDeviceLoadsNothingAndLogsNothing) {
        _renderer->SetGpuDevice({});
        _first->_environment = _skyMissing;
        LogRecorder log;

        EXPECT_FALSE(Fill()) << "no device, nothing to draw it on";
        LogEvent::Flush();

        EXPECT_EQ(_renderer->texturesCreated, 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"missing.hdr"}), 0u);
    }

    TEST_F(SceneSpatialEnvironmentTest, ANamedSecondSkyIsOneUploadOfBothAndAWeightThatMovesUploadsNothing) {
        ASSERT_TRUE(Fill());
        EXPECT_FALSE(Require(Filled().environment).blend.has_value()) << "one sky";
        _first->_blendWeight = 0.5f;
        ASSERT_TRUE(Fill());
        EXPECT_EQ(_renderer->texturesCreated, 1u) << "a weight with no second sky is not read";

        _first->_blendEnvironment = _skyB;
        ASSERT_TRUE(Fill());
        const Environment3D& environment = Require(Filled().environment);
        ASSERT_TRUE(environment.blend.has_value());
        EXPECT_EQ(environment.blend->weight, 0.5f);
        ASSERT_NE(environment.specular, nullptr);
        EXPECT_EQ(environment.specular->GetHeight(), static_cast<float>(2 * kEnvironmentFileHeight));
        EXPECT_EQ(_renderer->texturesCreated, 2u);
        EXPECT_GE(_renderer->waitIdleCalls, 1u) << "the single sky is let go after the GPU is idle";
        const IntrusivePtr<ITexture> pair = environment.specular;
        const uint32_t waits = _renderer->waitIdleCalls;

        for (const float weight : {0.0f, 1.0f, 0.25f}) {
            _first->_blendWeight = weight;
            ASSERT_TRUE(Fill());
            EXPECT_EQ(Require(Require(Filled().environment).blend).weight, weight);
        }
        EXPECT_EQ(Require(Filled().environment).specular, pair);
        EXPECT_EQ(_renderer->texturesCreated, 2u);
        EXPECT_EQ(_renderer->waitIdleCalls, waits);

        _first->_blendEnvironment = {};
        ASSERT_TRUE(Fill());
        EXPECT_FALSE(Require(Filled().environment).blend.has_value());
        EXPECT_EQ(_renderer->texturesCreated, 3u);
        EXPECT_GT(_renderer->waitIdleCalls, waits);
    }

    TEST_F(SceneSpatialEnvironmentTest, ASecondSkyThatFailsOrDoesNotFitLeavesTheFirstAloneWithOneReportAndNoRetry) {
        _first->_blendEnvironment = _skyMissing;
        _first->_blendWeight = 1.0f;
        LogRecorder log;

        ASSERT_TRUE(Fill());
        ASSERT_TRUE(Fill());
        LogEvent::Flush();

        EXPECT_FALSE(Require(Filled().environment).blend.has_value());
        EXPECT_EQ(_renderer->texturesCreated, 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Space", "missing.hdr.env", "first sky alone"}), 1u);

        MakeSource("missing.hdr", true);
        ASSERT_TRUE(Fill());
        EXPECT_FALSE(Require(Filled().environment).blend.has_value()) << "no retry until a path changes";

        const Vector<uint8_t> wide = MakeEnvironmentFileBytes({1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 2 * kEnvironmentFileWidth);
        const String widePath = _folder.PathOf("wide.hdr");
        WriteFile(Path(widePath + ".env"), StringView(reinterpret_cast<const char*>(wide.data()), wide.size()));
        _first->_blendEnvironment = PoolString::Intern(widePath);
        ASSERT_TRUE(Fill());
        ASSERT_TRUE(Fill());
        LogEvent::Flush();
        EXPECT_FALSE(Require(Filled().environment).blend.has_value());
        EXPECT_EQ(log.Count(LogLevel::Error, {"wide.hdr", "cannot be blended"}), 1u) << "a long temporary path cuts the end of the line off";

        _first->_blendEnvironment = _skyB;
        ASSERT_TRUE(Fill());
        EXPECT_TRUE(Require(Filled().environment).blend.has_value());
    }

    TEST_F(SceneSpatialEnvironmentTest, AFirstSkyThatFailsWithASecondNamedIsOneReportAndTheFlatAmbient) {
        _first->_environment = _skyMissing;
        _first->_blendEnvironment = _skyB;
        LogRecorder log;

        ASSERT_TRUE(Fill());
        ASSERT_TRUE(Fill());
        LogEvent::Flush();

        EXPECT_FALSE(Filled().environment.has_value());
        EXPECT_EQ(log.Count(LogLevel::Error, {"missing.hdr.env"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"missing.hdr.env", "flat ambient"}), 1u);
    }

    TEST_F(SceneSpatialEnvironmentTest, ADeviceResetLoadsThePairAgain) {
        _first->_blendEnvironment = _skyB;
        ASSERT_TRUE(Fill());

        RenderEvents::DeviceResetEvent::Emit(false);
        _renderer->SetGpuDevice(New<RecordingGpuDevice>());
        ASSERT_TRUE(Fill());

        EXPECT_TRUE(Require(Filled().environment).blend.has_value());
        EXPECT_EQ(_renderer->texturesCreated, 2u);
    }

    TEST_F(SceneSpatialEnvironmentTest, AClipMovesTheBlendTheFogTheSunAndTheExposureOfTheFilledScene) {
        const String xml = Format(R"(
<SceneManager><scenes><scene type="Scene" name="Space"><nodes>
  <node name="Day"><components><component type="AnimationPlayerComponent"><clip><tracks>
    <track path="child/Environment/component/EnvironmentComponent/blendWeight" kind="Float"><keys><key time="0" value="0"/><key time="1" value="1"/></keys></track>
    <track path="child/Environment/component/EnvironmentComponent/fogDensity" kind="Float"><keys><key time="0" value="0.25"/><key time="1" value="0.75"/></keys></track>
    <track path="child/Environment/component/EnvironmentComponent/fogColor" kind="Color"><keys>
      <key time="0"><color r="0" g="0" b="0" a="255"/></key><key time="1"><color r="200" g="100" b="50" a="255"/></key></keys></track>
    <track path="child/Sun/component/DirectionalLightComponent/color" kind="Color"><keys>
      <key time="0"><color r="255" g="255" b="255" a="255"/></key><key time="1"><color r="255" g="105" b="5" a="255"/></key></keys></track>
    <track path="child/Sun/component/DirectionalLightComponent/intensity" kind="Float"><keys><key time="0" value="2"/><key time="1" value="1"/></keys></track>
    <track path="child/Camera/component/Camera3DComponent/exposure" kind="Float"><keys><key time="0" value="1"/><key time="1" value="2"/></keys></track>
  </tracks></clip></component></components>
  <children>
    <node name="Camera"><components><component type="Camera3DComponent" tonemap="Agx"/></components></node>
    <node name="Sun"><components><component type="DirectionalLightComponent"/></components></node>
    <node name="Environment"><components><component type="EnvironmentComponent" environment="{}" blendEnvironment="{}" fogEnabled="true"/></components></node>
    <node name="Box"><components><component type="MeshRendererComponent"/></components></node>
  </children></node>
</nodes></scene></scenes></SceneManager>)",
                                  _skyA.ToStringView(), _skyB.ToStringView());
        ASSERT_NO_FATAL_FAILURE(LoadScene(xml));
        AnimationPlayerComponent& player = Require(Node("Day").GetComponent<AnimationPlayerComponent>());

        ASSERT_TRUE(player.Seek(0.5f));
        ASSERT_TRUE(Fill());

        EXPECT_EQ(Require(Require(Filled().environment).blend).weight, 0.5f);
        EXPECT_EQ(Filled().fog.density, 0.5f);
        EXPECT_EQ(Filled().fog.color.r, 100);
        EXPECT_EQ(Filled().fog.color.g, 50);
        EXPECT_EQ(Filled().light.intensity, 1.5f);
        EXPECT_EQ(Filled().light.color.g, 180);
        EXPECT_EQ(Filled().post.exposure, 1.5f);
        const IntrusivePtr<ITexture> pair = Require(Filled().environment).specular;

        ASSERT_TRUE(player.Seek(1.0f));
        ASSERT_TRUE(Fill());

        EXPECT_EQ(Require(Require(Filled().environment).blend).weight, 1.0f);
        EXPECT_EQ(Filled().light.color.g, 105);
        EXPECT_EQ(Filled().post.exposure, 2.0f);
        EXPECT_EQ(Require(Filled().environment).specular, pair);
        EXPECT_EQ(_renderer->texturesCreated, 1u);
    }

    TEST_F(SceneSpatialEnvironmentTest, ASteadyFrameWithAnEnvironmentAndFogAllocatesNothing) {
        ASSERT_TRUE(Fill());
        SceneSpatialSystem& system = *_system;

        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });
    }

    TEST_F(SceneSpatialEnvironmentTest, ASteadyFrameWithABlendWhoseWeightMovesAllocatesNothing) {
        _first->_blendEnvironment = _skyB;
        ASSERT_TRUE(Fill());
        SceneSpatialSystem& system = *_system;
        _first->_blendWeight = 0.5f;

        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });
    }

    namespace {

        constexpr StringView kSkyNode = R"(<node name="Sky"><components><component type="EnvironmentComponent" environment="assets/sky.hdr"/></components></node>)";

        /// `content_validate` and the control API over a scene with an environment node in a content root of its own
        class EnvironmentContentTest : public ContentValidateFixture {
        protected:
            void SetUp() override {
                ContentValidateFixture::SetUp();
                const auto provider = [this] { return _active; };
                RegisterSceneControl(_service, provider, {}, &_history);
                RegisterSceneUndoControl(_service, provider, _history);
                RegisterSceneSaveControl(_service, provider, [this] { return _provided; });
            }

            void TearDown() override {
                _history.Clear();
                ContentValidateFixture::TearDown();
            }

            void Cook(const char* file = "assets/sky.hdr.env", uint32_t width = kEnvironmentFileWidth) const {
                const Vector<uint8_t> bytes = MakeEnvironmentFileBytes({0.2f, 0.4f, 0.8f}, {0.5f, 0.3f, 0.1f}, width);
                Write(file, StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
            }

            EnvironmentComponent& Sky() {
                return Require(Require(FindNodeBelow(_active->GetRootNode(), "Sky")).GetComponent<EnvironmentComponent>());
            }

            ControlReply Control(StringView method, StringView params = {}) {
                return CallControlText(_service, 1, method, params);
            }

            SceneEditHistory _history;
        };

    }  // namespace

    TEST_F(EnvironmentContentTest, ACookedImageIsCleanAndAMissingOrForeignEnvFileIsAnErrorNamingTheField) {
        ASSERT_NO_FATAL_FAILURE(Start(kSkyNode));
        Cook();
        EXPECT_TRUE(BriefsOf(Validate()).empty());

        RemoveFileIfPresent(Root() / "assets/sky.hdr.env");
        const ContentValidateAnswer missing = Validate();
        ASSERT_EQ(BriefsOf(missing), Vector<String>{"Error Component Sky|EnvironmentComponent|environment"});
        const String message = MessageOf(missing, "Error Component Sky|EnvironmentComponent|environment");
        EXPECT_NE(message.find("BagiTextureCook"), String::npos) << message.c_str();
        EXPECT_NE(message.find("sky.hdr.env"), String::npos) << message.c_str();
        EXPECT_NE(message.find("is missing"), String::npos) << message.c_str();
        EXPECT_FALSE(missing.ok);

        Write("assets/sky.hdr.env", "bytes of some other file");
        const ContentValidateAnswer foreign = Validate();
        ASSERT_EQ(BriefsOf(foreign), Vector<String>{"Error Component Sky|EnvironmentComponent|environment"});
        const String foreignMessage = MessageOf(foreign, "Error Component Sky|EnvironmentComponent|environment");
        EXPECT_NE(foreignMessage.find("is not a file of the cook"), String::npos) << foreignMessage.c_str();
    }

    TEST_F(EnvironmentContentTest, ASecondSkyThatIsNotCookedOrDoesNotFitIsAnErrorOfItsField) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="Sky"><components><component type="EnvironmentComponent" environment="assets/sky.hdr" blendEnvironment="assets/dusk.hdr"/></components></node>)"));
        const String field = "Error Component Sky|EnvironmentComponent|blendEnvironment";
        Cook();

        const ContentValidateAnswer missing = Validate();
        ASSERT_EQ(BriefsOf(missing), Vector<String>{field});
        EXPECT_NE(MessageOf(missing, field).find("dusk.hdr.env"), String::npos) << MessageOf(missing, field).c_str();

        Cook("assets/dusk.hdr.env");
        EXPECT_TRUE(BriefsOf(Validate()).empty());

        Cook("assets/dusk.hdr.env", 2 * kEnvironmentFileWidth);
        const ContentValidateAnswer unlike = Validate();
        ASSERT_EQ(BriefsOf(unlike), Vector<String>{field});
        const String message = MessageOf(unlike, field);
        for (const char* part : {"assets/sky.hdr", "assets/dusk.hdr", "16 x 8", "32 x 16"}) {
            EXPECT_NE(message.find(part), String::npos) << message.c_str();
        }
    }

    TEST_F(EnvironmentContentTest, ASecondSkyWithoutAFirstIsAWarning) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="Sky"><components><component type="EnvironmentComponent" blendEnvironment="assets/dusk.hdr"/></components></node>)"));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(BriefsOf(answer), Vector<String>{"Warning Component Sky|EnvironmentComponent|blendEnvironment"});
        EXPECT_TRUE(answer.ok);
    }

    TEST_F(EnvironmentContentTest, NumbersThatAreNoLightOrNoFogAreErrorsAndAFogWithNoImageIsClean) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="Sky"><components><component type="EnvironmentComponent" fogEnabled="true"/></components></node>)"));
        EXPECT_TRUE(BriefsOf(Validate()).empty()) << "an empty path is no image, and the fog works";

        Sky()._intensity = -1.0f;
        Sky()._skyIntensity = std::numeric_limits<float>::quiet_NaN();
        Sky()._fogDensity = -0.5f;
        EXPECT_EQ(BriefsOf(Validate()), (Vector<String>{"Error Component Sky|EnvironmentComponent|intensity", "Error Component Sky|EnvironmentComponent|skyIntensity",
                                                        "Error Component Sky|EnvironmentComponent|fogDensity"}));
    }

    TEST_F(EnvironmentContentTest, ASceneFileThatNamesAnImageThatIsNotCookedIsReportedByContentValidate) {
        ASSERT_NO_FATAL_FAILURE(Start(kSkyNode));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(answer.errors, 1u);
        EXPECT_FALSE(answer.ok);
    }

    TEST_F(EnvironmentContentTest, TheControlApiReadsAndWritesTheFieldsAndAnUndoRestoresThem) {
        ASSERT_NO_FATAL_FAILURE(Start(kSkyNode));
        Cook();

        const ControlReply got = Control("scene_get", R"({"node":"Sky","component":"EnvironmentComponent"})");
        ASSERT_TRUE(got.IsOk()) << got.ErrorMessage().c_str();
        const String listed(got.Text());
        for (const char* field : {"environment", "blendEnvironment", "blendWeight", "intensity", "yawDegrees", "showSky", "skyIntensity", "fogEnabled", "fogColor", "fogDensity", "fogHeightFalloff",
                                  "fogBaseHeight", "fogStartDistance"}) {
            EXPECT_NE(listed.find(Format("\"{}\"", field)), String::npos) << field;
        }

        for (const char* write :
             {R"({"node":"Sky","component":"EnvironmentComponent","path":"intensity","value":3})", R"({"node":"Sky","component":"EnvironmentComponent","path":"yawDegrees","value":90})",
              R"({"node":"Sky","component":"EnvironmentComponent","path":"showSky","value":false})", R"({"node":"Sky","component":"EnvironmentComponent","path":"fogDensity","value":0.25})"}) {
            const ControlReply reply = Control("scene_set", write);
            ASSERT_TRUE(reply.IsOk()) << write << ": " << reply.ErrorMessage().c_str();
        }
        EXPECT_EQ(Sky()._intensity, 3.0f);
        EXPECT_EQ(Sky()._yawDegrees, 90.0f);
        EXPECT_FALSE(Sky()._showSky);
        EXPECT_EQ(Sky()._fogDensity, 0.25f);

        // What Fill() puts into the scene of the pass is read from these fields at every frame
        EXPECT_NEAR(Sky().GetYawRadians(), std::numbers::pi_v<float> / 2.0f, kTolerance);

        ASSERT_TRUE(Control("undo").IsOk());
        EXPECT_EQ(Sky()._fogDensity, EnvironmentComponent::kDefaultFogDensity);
        ASSERT_TRUE(Control("undo", R"({"steps":3})").IsOk());
        EXPECT_EQ(Sky()._intensity, 1.0f);
        EXPECT_EQ(Sky()._yawDegrees, 0.0f);
        EXPECT_TRUE(Sky()._showSky);
    }

    TEST_F(EnvironmentContentTest, ASavedSceneHoldsOnlyWhatDiffersFromTheDefaults) {
        ASSERT_NO_FATAL_FAILURE(Start(kSkyNode));
        Cook();
        ASSERT_TRUE(Control("scene_set", R"({"node":"Sky","component":"EnvironmentComponent","path":"yawDegrees","value":45})").IsOk());
        ASSERT_TRUE(Control("scene_set", R"({"node":"Sky","component":"EnvironmentComponent","path":"fogEnabled","value":true})").IsOk());

        const ControlReply saved = Control("scene_save");

        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        const String file = ReadFile(Root() / "config/SceneConfig.xml");
        EXPECT_NE(file.find("yawDegrees=\"45\""), String::npos) << file.c_str();
        EXPECT_NE(file.find("fogEnabled=\"true\""), String::npos) << file.c_str();
        EXPECT_EQ(file.find("skyIntensity"), String::npos) << "a field at its default is not written";
        EXPECT_EQ(file.find("fogColor"), String::npos) << file.c_str();
    }

}  // namespace BECore::Tests
