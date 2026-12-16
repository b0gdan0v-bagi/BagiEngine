#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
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
#include <Common/TempPath.h>
#include <Events/RenderEvents.h>
#include <gtest/gtest.h>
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
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(xml));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Space"_intern);
                ASSERT_NE(_scene, nullptr);
                _system = _scene->FindSystem<SceneSpatialSystem>();
                ASSERT_NE(_system, nullptr);
                _first = Node("First").GetComponent<EnvironmentComponent>();
                _second = Node("Second").GetComponent<EnvironmentComponent>();
                ASSERT_NE(_first, nullptr);
                ASSERT_NE(_second, nullptr);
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

    TEST_F(SceneSpatialEnvironmentTest, ASteadyFrameWithAnEnvironmentAndFogAllocatesNothing) {
        ASSERT_TRUE(Fill());
        SceneSpatialSystem& system = *_system;

        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });
    }

}  // namespace BECore::Tests
