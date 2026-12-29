#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/DepthOfField.h>
#include <BECore/Renderer/Render3D/MotionBlur.h>
#include <BECore/Renderer/Render3D/MotionVectors.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Origin/OriginShiftComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/DirectionalLightComponent.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/LogRecorder.h>
#include <Common/MathTestSupport.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/RecordingTextWindow.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <chrono>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-5f;

        // "Space" looks down on two equal boxes and a floor, with a 2D quad on a negative layer. "Flat" is 2D alone. "Blind" has a mesh and no camera
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Space"><nodes>
    <node name="Backdrop" layer="-5"><components>
      <component type="TransformComponent"/><component type="RectComponent" width="10" height="10"/><component type="QuadRendererComponent"/>
    </components></node>
    <node name="Eye"><components>
      <component type="TransformComponent" y="8" scaleX="3" scaleY="3" scaleZ="3"><rotation x="-0.70710678" y="0" z="0" w="0.70710678"/></component>
      <component type="Camera3DComponent" fovYDegrees="90" nearPlane="0.5" farPlane="50"/>
    </components></node>
    <node name="Sun"><components>
      <component type="TransformComponent" x="1" y="2" z="3"><rotation x="-0.70710678" y="0" z="0" w="0.70710678"/></component>
      <component type="DirectionalLightComponent" intensity="2" ambientIntensity="0.5" castShadow="true" shadowRadius="7" shadowResolution="256" shadowBias="0.1">
        <color r="255" g="0" b="0" a="255"/>
      </component>
    </components></node>
    <node name="Group"><components><component type="TransformComponent" x="1" y="2" z="3"/></components><children>
      <node name="Left"><components>
        <component type="TransformComponent" x="-2"/><component type="MeshRendererComponent"/>
      </components></node>
      <node name="Right"><components>
        <component type="TransformComponent" x="2"/><component type="MeshRendererComponent"/>
      </components></node>
    </children></node>
    <node name="Floor"><components>
      <component type="MeshRendererComponent" shape="Plane"><size x="9" y="1" z="9"/><material><tint r="0" g="255" b="0" a="255"/></material></component>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Flat"><nodes>
    <node name="Quad"><components>
      <component type="TransformComponent"/><component type="RectComponent" width="10" height="10"/><component type="QuadRendererComponent"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Cascaded"><nodes>
    <node name="Sun"><components>
      <component type="DirectionalLightComponent" castShadow="true" shadowCascades="3" shadowDistance="40"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Blind"><nodes>
    <node name="Box"><components><component type="MeshRendererComponent"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// Counts who asks for the device
        class WatchedRenderer : public RecordingRenderer {
        public:
            IGpuDevice* GetGpuDevice() override {
                ++deviceAsks;
                return RecordingRenderer::GetGpuDevice();
            }

            uint32_t deviceAsks = 0;
        };

        /// Notes how much was drawn in 2D when the last pass began
        class OrderedGpuDevice : public RecordingGpuDevice {
        public:
            explicit OrderedGpuDevice(const RecordingRenderer& renderer) : _renderer(renderer) {}

            void BeginPass(const PassDesc& desc) override {
                drawnBeforeThePass = _renderer.calls.size();
                RecordingGpuDevice::BeginPass(desc);
            }

            size_t drawnBeforeThePass = 0;

        private:
            const RecordingRenderer& _renderer;
        };

        /// The draws of the last frame that shaded colour: the ones after the shadow map's
        Vector<const RecordedDraw*> LitDraws(const RecordingGpuDevice& device) {
            Vector<const RecordedDraw*> lit;
            for (const RecordedDraw& draw : device.draws) {
                if (draw.depthTextures[1] != nullptr) {
                    lit.push_back(&draw);
                }
            }
            return lit;
        }

        class HeadlessWindow : public RecordingTextWindow {
        public:
            bool IsHeadless() const override {
                return true;
            }
        };

        Vec3 PlaceOf(const Mat4& model) {
            return model.TransformPoint({});
        }

    }  // namespace

    class SceneSpatialTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            UseNewRenderer();
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kScenesXml));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            ASSERT_NE(GetScene().FindSystem<SceneSpatialSystem>(), nullptr);
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetMainWindowManager().SetMainWindow({});
        }

        void UseNewRenderer() {
            _renderer = New<WatchedRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        IntrusivePtr<OrderedGpuDevice> GiveADevice() {
            IntrusivePtr<OrderedGpuDevice> device = New<OrderedGpuDevice>(*_renderer);
            _renderer->SetGpuDevice(device);
            return device;
        }

        Scene& GetScene(StringView name = "Space") const {
            return *_manager->GetSceneByName(PoolString::Intern(name));
        }

        SceneNode& Node(StringView name, StringView scene = "Space") const {
            return Require(FindNodeBelow(GetScene(scene).GetRootNode(), name));
        }

        void Draw(StringView scene = "Space") {
            _renderer->ClearCalls();
            GetScene(scene).Draw();
        }

        /// The scene "Space" has a system from its load
        SceneSpatialSystem& System() const {
            return *GetScene().FindSystem<SceneSpatialSystem>();
        }

        /// How many instances the next frame would draw
        size_t FillCount() {
            return System().Fill(*_renderer) ? System().GetFilledScene().instances.size() : 0;
        }

        /// Two boxes of a body and a face each, and the plane
        static constexpr size_t kInstances = 5;

        IntrusivePtr<WatchedRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SceneSpatialTest, ThePassesComeBeforeEveryTwoDDrawAndKeepTheFrame) {
        const auto device = GiveADevice();

        Draw();

        ASSERT_TRUE(device->errors.empty()) << device->errors.front().c_str();
        const auto passes = device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 2u);
        EXPECT_FALSE(passes[0]->pass.colorAttachment) << "the shadow map first";
        EXPECT_EQ(passes[1]->pass.colorLoadOp, PassLoadOp::Load);
        EXPECT_EQ(device->drawnBeforeThePass, 0u) << "a node of a negative layer is over the 3D too";
        EXPECT_FALSE(_renderer->calls.empty());
    }

    TEST_F(SceneSpatialTest, EqualShapesAreOneInstancedDrawAndModelsFollowTheirParents) {
        const auto device = GiveADevice();

        Draw();

        auto lit = LitDraws(*device);
        ASSERT_EQ(lit.size(), 3u) << "the bodies of the boxes, their faces, the plane";
        EXPECT_EQ(lit[0]->instanceCount, 2u);
        EXPECT_EQ(lit[1]->instanceCount, 2u);
        EXPECT_EQ(lit[2]->instanceCount, 1u);
        EXPECT_EQ(PlaceOf(lit[0]->InstanceAs<InstanceData>(0).model), Vec3(-1.0f, 2.0f, 3.0f));
        EXPECT_EQ(PlaceOf(lit[0]->InstanceAs<InstanceData>(1).model), Vec3(3.0f, 2.0f, 3.0f));
        EXPECT_NE(lit[2]->InstanceAs<InstanceData>(0).tint, lit[0]->InstanceAs<InstanceData>(0).tint);

        Node("Group").FindTransform()->SetPosition({3.0f, 0.0f, 0.0f});
        device->draws.clear();
        device->NewFrame();
        Draw();

        lit = LitDraws(*device);
        ASSERT_EQ(lit.size(), 3u);
        EXPECT_EQ(PlaceOf(lit[0]->InstanceAs<InstanceData>(0).model), Vec3(1.0f, 0.0f, 0.0f));
        EXPECT_EQ(PlaceOf(lit[1]->InstanceAs<InstanceData>(1).model), Vec3(5.0f, 0.0f, 0.0f));
    }

    TEST(SpatialMeshKeyTest, EqualKeysHashEqualAlsoWithNegativeZero) {
        const SpatialMeshKey plain{MeshShape::Plane, {1.5f, 0.0f, 2.0f}, 0.0f, 0};
        const SpatialMeshKey negative{MeshShape::Plane, {1.5f, -0.0f, 2.0f}, -0.0f, 0};
        ASSERT_TRUE(plain == negative);
        EXPECT_EQ(SpatialMeshKeyHash{}(plain), SpatialMeshKeyHash{}(negative));
    }

    TEST_F(SceneSpatialTest, EqualSpheresAreOneInstancedDrawWithNoFaceAndLoadWithNoFinding) {
        const auto device = GiveADevice();
        for (const StringView name : {"Left", "Right"}) {
            const auto mesh = Node(name).GetComponent<MeshRendererComponent>();
            mesh->_shape = MeshShape::Sphere;
            ComponentProblems problems;
            mesh->ReportProblems(Node(name), problems);
            EXPECT_TRUE(problems.GetAll().empty());
        }
        // The radius is that of a rounded box: it makes no sphere a shape of its own
        Node("Right").GetComponent<MeshRendererComponent>()->_radius = 0.4f;

        Draw();

        const auto lit = LitDraws(*device);
        ASSERT_EQ(lit.size(), 2u) << "the bodies of the spheres and the plane";
        EXPECT_EQ(lit[0]->instanceCount, 2u);

        const auto mesh = Node("Left").GetComponent<MeshRendererComponent>();
        mesh->_size.y = 0.0f;
        ComponentProblems problems;
        mesh->ReportProblems(Node("Left"), problems);
        ASSERT_EQ(problems.GetAll().size(), 1u);
        EXPECT_EQ(problems.GetAll().front().field, "size");
    }

    TEST_F(SceneSpatialTest, ACameraWithoutTonemapFieldsDrawsStraightAndTheTonemapComesFromTheCamera) {
        GiveADevice();
        Draw();
        EXPECT_EQ(System().GetFilledScene().post.tonemap, Tonemap::None);
        EXPECT_EQ(System().GetFilledScene().post.exposure, 1.0f);

        const auto camera = Node("Eye").GetComponent<Camera3DComponent>();
        camera->_tonemap = Tonemap::Agx;
        camera->_exposure = 2.5f;
        Draw();
        EXPECT_EQ(System().GetFilledScene().post.tonemap, Tonemap::Agx);
        EXPECT_EQ(System().GetFilledScene().post.exposure, 2.5f);
    }

    TEST_F(SceneSpatialTest, TheAnisotropyOfTheFilledSceneIsThatOfTheCameraAtEveryFill) {
        GiveADevice();
        Draw();
        EXPECT_EQ(System().GetFilledScene().anisotropy, 1u);

        const auto camera = Node("Eye").GetComponent<Camera3DComponent>();
        camera->_anisotropy = 8;
        Draw();
        EXPECT_EQ(System().GetFilledScene().anisotropy, 8u);

        camera->_anisotropy = 1;
        Draw();
        EXPECT_EQ(System().GetFilledScene().anisotropy, 1u) << "the scene is reused, and nothing of the last fill stays";
    }

    TEST_F(SceneSpatialTest, TheAmbientOcclusionFieldsOfTheCameraReachTheFilledSceneWithoutATonemap) {
        GiveADevice();
        Draw();
        EXPECT_EQ(AmbientOcclusionStrengthOf(System().GetFilledScene().ambientOcclusion), 0.0f) << "a camera that does not ask has none";

        const auto camera = Node("Eye").GetComponent<Camera3DComponent>();
        camera->_ambientOcclusionStrength = 0.75f;
        camera->_ambientOcclusionRadius = 2.0f;
        camera->_ambientOcclusionQuality = AmbientOcclusionQuality::High;
        Draw();
        const AmbientOcclusionSettings& on = System().GetFilledScene().ambientOcclusion;
        EXPECT_EQ(on.strength, 0.75f);
        EXPECT_EQ(on.radius, 2.0f);
        EXPECT_EQ(on.quality, AmbientOcclusionQuality::High);
        EXPECT_EQ(System().GetFilledScene().post.tonemap, Tonemap::None);

        camera->_ambientOcclusionStrength = 0.0f;
        Draw();
        EXPECT_EQ(System().GetFilledScene().ambientOcclusion.strength, 0.0f) << "the scene is reused, and nothing of the last fill stays";
    }

    TEST_F(SceneSpatialTest, TheScreenReflectionFieldsOfTheCameraReachTheFilledSceneAndDefaultToOff) {
        GiveADevice();
        Draw();
        EXPECT_FALSE(IsScreenReflectionOn(System().GetFilledScene().screenReflections)) << "a camera that does not ask has none";

        const auto camera = Node("Eye").GetComponent<Camera3DComponent>();
        camera->_screenReflectionStrength = 0.75f;
        camera->_screenReflectionMaxRoughness = 0.25f;
        camera->_screenReflectionMaxDistance = 12.0f;
        camera->_screenReflectionThickness = 0.2f;
        Draw();
        const ScreenReflectionSettings& on = System().GetFilledScene().screenReflections;
        EXPECT_EQ(on.strength, 0.75f);
        EXPECT_EQ(on.maxRoughness, 0.25f);
        EXPECT_EQ(on.maxDistance, 12.0f);
        EXPECT_EQ(on.thickness, 0.2f);

        camera->_screenReflectionStrength = 0.0f;
        Draw();
        EXPECT_FALSE(IsScreenReflectionOn(System().GetFilledScene().screenReflections)) << "the scene is reused, and nothing of the last fill stays";
    }

    TEST_F(SceneSpatialTest, TheBloomFieldsOfTheCameraReachThePostSettingsAndDefaultToOff) {
        GiveADevice();
        Draw();
        const BloomSettings& off = System().GetFilledScene().post.bloom;
        EXPECT_EQ(off.strength, 0.0f);
        EXPECT_EQ(off.threshold, 1.0f);
        EXPECT_EQ(off.knee, 0.5f);
        EXPECT_EQ(off.levels, 5u);

        const auto camera = Node("Eye").GetComponent<Camera3DComponent>();
        camera->_bloomStrength = 0.75f;
        camera->_bloomThreshold = 2.0f;
        camera->_bloomKnee = 0.25f;
        camera->_bloomLevels = 3;
        Draw();
        const BloomSettings& on = System().GetFilledScene().post.bloom;
        EXPECT_EQ(on.strength, 0.75f);
        EXPECT_EQ(on.threshold, 2.0f);
        EXPECT_EQ(on.knee, 0.25f);
        EXPECT_EQ(on.levels, 3u);
    }

    TEST_F(SceneSpatialTest, ACameraReadsItsBloomFromContentAndAFileWithoutTheFieldsReadsTheDefaults) {
        constexpr const char* kXml = R"(
<SceneManager><scenes><scene type="Scene" name="Glowing"><nodes>
  <node name="Eye"><components><component type="Camera3DComponent" tonemap="Aces" bloomStrength="0.5" bloomThreshold="1.5" bloomKnee="0.1" bloomLevels="4"/></components></node>
  <node name="Plain"><components><component type="Camera3DComponent" tonemap="Aces"/></components></node>
</nodes></scene></scenes></SceneManager>)";
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kXml));
        const IntrusivePtr<SceneManager> manager = LoadTestScenes(deserializer);
        ASSERT_FALSE(deserializer.HasErrors());
        manager->Initialize();

        Scene& scene = Require(manager->GetSceneByName("Glowing"_intern));
        const Camera3DComponent& glowing = Require(Require(FindNodeBelow(scene.GetRootNode(), "Eye")).GetComponent<Camera3DComponent>());
        EXPECT_EQ(glowing._bloomStrength, 0.5f);
        EXPECT_EQ(glowing._bloomThreshold, 1.5f);
        EXPECT_EQ(glowing._bloomKnee, 0.1f);
        EXPECT_EQ(glowing._bloomLevels, 4u);
        const Camera3DComponent& plain = Require(Require(FindNodeBelow(scene.GetRootNode(), "Plain")).GetComponent<Camera3DComponent>());
        EXPECT_EQ(plain._bloomStrength, 0.0f);
        EXPECT_EQ(plain._bloomThreshold, 1.0f);
        EXPECT_EQ(plain._bloomKnee, 0.5f);
        EXPECT_EQ(plain._bloomLevels, 5u);
    }

    TEST_F(SceneSpatialTest, TheLdrFieldsOfTheCameraReachThePostSettingsAndDefaultToOff) {
        GiveADevice();
        Draw();
        const LdrSettings& off = System().GetFilledScene().post.ldr;
        EXPECT_FALSE(off.fxaa);
        EXPECT_EQ(off.grade.lut, nullptr);
        EXPECT_EQ(off.grade.strength, 1.0f);
        EXPECT_EQ(off.vignette.strength, 0.0f);
        EXPECT_EQ(off.vignette.radius, 0.5f);

        const auto camera = Node("Eye").GetComponent<Camera3DComponent>();
        camera->_fxaa = true;
        camera->_lutStrength = 0.25f;
        camera->_vignetteStrength = 0.75f;
        camera->_vignetteRadius = 0.125f;
        Draw();
        const LdrSettings& on = System().GetFilledScene().post.ldr;
        EXPECT_TRUE(on.fxaa);
        EXPECT_EQ(on.grade.strength, 0.25f);
        EXPECT_EQ(on.vignette.strength, 0.75f);
        EXPECT_EQ(on.vignette.radius, 0.125f);
        EXPECT_EQ(on.grade.lut, nullptr) << "no path, no table";
    }

    TEST_F(SceneSpatialTest, ACameraReadsItsLdrFieldsFromContentAndAFileWithoutThemReadsTheDefaults) {
        constexpr const char* kXml = R"(
<SceneManager><scenes><scene type="Scene" name="Graded"><nodes>
  <node name="Eye"><components><component type="Camera3DComponent" tonemap="Aces" fxaa="true" lutTexture="assets/grade.png" lutStrength="0.5" vignetteStrength="0.25" vignetteRadius="0.75"/></components></node>
  <node name="Plain"><components><component type="Camera3DComponent" tonemap="Aces"/></components></node>
</nodes></scene></scenes></SceneManager>)";
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kXml));
        const IntrusivePtr<SceneManager> manager = LoadTestScenes(deserializer);
        ASSERT_FALSE(deserializer.HasErrors());
        manager->Initialize();

        Scene& scene = Require(manager->GetSceneByName("Graded"_intern));
        const Camera3DComponent& graded = Require(Require(FindNodeBelow(scene.GetRootNode(), "Eye")).GetComponent<Camera3DComponent>());
        EXPECT_TRUE(graded._fxaa);
        EXPECT_EQ(graded._lutTexture, "assets/grade.png"_intern);
        EXPECT_EQ(graded._lutStrength, 0.5f);
        EXPECT_EQ(graded._vignetteStrength, 0.25f);
        EXPECT_EQ(graded._vignetteRadius, 0.75f);
        const Camera3DComponent& plain = Require(Require(FindNodeBelow(scene.GetRootNode(), "Plain")).GetComponent<Camera3DComponent>());
        EXPECT_FALSE(plain._fxaa);
        EXPECT_TRUE(plain._lutTexture.Empty());
        EXPECT_EQ(plain._lutStrength, 1.0f);
        EXPECT_EQ(plain._vignetteStrength, 0.0f);
        EXPECT_EQ(plain._vignetteRadius, 0.5f);
    }

    TEST_F(SceneSpatialTest, TheDepthOfFieldFieldsOfTheCameraReachThePostSettingsAndDefaultToOff) {
        GiveADevice();
        Draw();
        const DepthOfFieldSettings& depthOfField = System().GetFilledScene().post.depthOfField;
        EXPECT_EQ(depthOfField.aperture, 0.0f) << "off until a camera asks";

        const auto camera = Node("Eye").GetComponent<Camera3DComponent>();
        camera->_dofAperture = 0.5f;
        camera->_dofFocusDistance = 3.0f;
        camera->_dofMaxBlur = 0.01f;
        Draw();

        EXPECT_EQ(depthOfField.aperture, 0.5f);
        EXPECT_EQ(depthOfField.focusDistance, 3.0f);
        EXPECT_EQ(depthOfField.maxBlur, 0.01f);
    }

    TEST_F(SceneSpatialTest, ACameraReadsItsDepthOfFieldFromContentAndAFileWithoutTheFieldsAsksForNone) {
        constexpr const char* kXml = R"(
<SceneManager><scenes><scene type="Scene" name="Focused"><nodes>
  <node name="Eye"><components><component type="Camera3DComponent" tonemap="Aces" dofAperture="0.25" dofFocusDistance="4" dofFocusNode="mark" dofMaxBlur="0.03"/></components></node>
  <node name="Plain"><components><component type="Camera3DComponent" tonemap="Aces"/></components></node>
  <node name="Mark" refId="mark"/>
</nodes></scene></scenes></SceneManager>)";
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kXml));
        const IntrusivePtr<SceneManager> manager = LoadTestScenes(deserializer);
        ASSERT_FALSE(deserializer.HasErrors());
        manager->Initialize();

        Scene& scene = Require(manager->GetSceneByName("Focused"_intern));
        const Camera3DComponent& focused = Require(Require(FindNodeBelow(scene.GetRootNode(), "Eye")).GetComponent<Camera3DComponent>());
        EXPECT_EQ(focused._dofAperture, 0.25f);
        EXPECT_EQ(focused._dofFocusDistance, 4.0f);
        EXPECT_EQ(focused._dofMaxBlur, 0.03f);
        EXPECT_EQ(focused._dofFocusNode.Get(focused.GetNode()), FindNodeBelow(scene.GetRootNode(), "Mark"));
        const Camera3DComponent& plain = Require(Require(FindNodeBelow(scene.GetRootNode(), "Plain")).GetComponent<Camera3DComponent>());
        EXPECT_FALSE(IsDepthOfFieldOn(plain.MakePostSettings().depthOfField));
        EXPECT_TRUE(plain._dofFocusNode.IsEmpty());
    }

    TEST_F(SceneSpatialTest, ACameraReadsItsTemporalAaFromContentAndAFileWithoutTheFieldsAsksForNone) {
        constexpr const char* kXml = R"(
<SceneManager><scenes><scene type="Scene" name="Steady"><nodes>
  <node name="Eye"><components><component type="Camera3DComponent" tonemap="Aces" taa="true" taaSharpness="0.5"/></components></node>
  <node name="Plain"><components><component type="Camera3DComponent" tonemap="Aces"/></components></node>
</nodes></scene></scenes></SceneManager>)";
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kXml));
        const IntrusivePtr<SceneManager> manager = LoadTestScenes(deserializer);
        ASSERT_FALSE(deserializer.HasErrors());
        manager->Initialize();

        Scene& scene = Require(manager->GetSceneByName("Steady"_intern));
        const Camera3DComponent& steady = Require(Require(FindNodeBelow(scene.GetRootNode(), "Eye")).GetComponent<Camera3DComponent>());
        EXPECT_TRUE(steady.MakePostSettings().taa.enabled);
        EXPECT_EQ(steady.MakePostSettings().taa.sharpness, 0.5f);
        const Camera3DComponent& plain = Require(Require(FindNodeBelow(scene.GetRootNode(), "Plain")).GetComponent<Camera3DComponent>());
        EXPECT_FALSE(plain.MakePostSettings().taa.enabled);
    }

    TEST_F(SceneSpatialTest, ACameraReadsItsMotionBlurFromContentAndAFileWithoutTheFieldsAsksForNone) {
        constexpr const char* kXml = R"(
<SceneManager><scenes><scene type="Scene" name="Fast"><nodes>
  <node name="Eye"><components><component type="Camera3DComponent" tonemap="Aces" motionBlurStrength="0.5" motionBlurMaxLength="0.03"/></components></node>
  <node name="Plain"><components><component type="Camera3DComponent" tonemap="Aces"/></components></node>
</nodes></scene></scenes></SceneManager>)";
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kXml));
        const IntrusivePtr<SceneManager> manager = LoadTestScenes(deserializer);
        ASSERT_FALSE(deserializer.HasErrors());
        manager->Initialize();

        Scene& scene = Require(manager->GetSceneByName("Fast"_intern));
        const Camera3DComponent& fast = Require(Require(FindNodeBelow(scene.GetRootNode(), "Eye")).GetComponent<Camera3DComponent>());
        EXPECT_EQ(fast.MakePostSettings().motionBlur.strength, 0.5f);
        EXPECT_EQ(fast.MakePostSettings().motionBlur.maxLength, 0.03f);
        const Camera3DComponent& plain = Require(Require(FindNodeBelow(scene.GetRootNode(), "Plain")).GetComponent<Camera3DComponent>());
        EXPECT_FALSE(IsMotionBlurOn(plain.MakePostSettings().motionBlur));
    }

    TEST_F(SceneSpatialTest, AMotionIdStaysWithItsInstanceAndIsNeverTakenByALaterRenderer) {
        GiveADevice();
        const auto ids = [this] {
            Vector<uint64_t> found;
            EXPECT_EQ(FillCount(), kInstances);
            for (const MeshInstance& instance : System().GetFilledScene().instances) {
                EXPECT_NE(instance.motionId, 0u);
                EXPECT_EQ(eastl::find(found.begin(), found.end(), instance.motionId), found.end()) << "one instance each";
                found.push_back(instance.motionId);
            }
            return found;
        };

        const Vector<uint64_t> before = ids();
        Node("Left").FindTransform()->SetPosition({-3.0f, 0.0f, 0.0f});
        EXPECT_EQ(ids(), before) << "a moved thing is the same thing";

        // The new renderer may well be made where the old one was
        SceneNode& left = Node("Left");
        left.RemoveComponent(Require(left.GetComponent<MeshRendererComponent>()));
        left.AddComponent(New<MeshRendererComponent>());
        const Vector<uint64_t> after = ids();

        ASSERT_EQ(after.size(), before.size());
        size_t kept = 0;
        for (const uint64_t id : after) {
            kept += eastl::find(before.begin(), before.end(), id) != before.end() ? 1 : 0;
        }
        EXPECT_EQ(kept, kInstances - 2) << "the body and the face of the new renderer are new things";
    }

    TEST_F(SceneSpatialTest, ModelRenderersOfOneFileHaveMotionIdsOfTheirOwn) {
        GiveADevice();
        TestTempFolder folder{"spatial_motion"};
        const ScopedContentMount mount(folder.Root());
        GlbBuilder builder;
        const uint32_t triangle = builder.Accessor<float>("VEC3", {-0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
        const Vector<uint8_t> file = builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}}],"nodes":[{{"mesh":0}},{{"mesh":0}}])", triangle));
        const PoolString path = PoolString::Intern(folder.Write("two.glb", String(reinterpret_cast<const char*>(file.data()), file.size())));
        for (const StringView name : {"Left", "Right"}) {
            SceneNode& node = Node(name);
            node.GetComponent<MeshRendererComponent>()->SetEnabled(false);
            const IntrusivePtr<ModelRendererComponent> model = New<ModelRendererComponent>();
            model->_model = path;
            node.AddComponent(model);
        }
        Node("Floor").GetComponent<MeshRendererComponent>()->SetEnabled(false);

        ASSERT_EQ(FillCount(), 4u) << "two nodes of the file, twice";

        const Vector<MeshInstance>& instances = System().GetFilledScene().instances;
        for (size_t i = 0; i < instances.size(); ++i) {
            EXPECT_NE(instances[i].motionId, 0u);
            for (size_t other = 0; other < i; ++other) {
                EXPECT_NE(instances[i].motionId, instances[other].motionId);
            }
        }
    }

    TEST_F(SceneSpatialTest, AnotherViewCameraAndCutHistoryAreACutOfThePicture) {
        GiveADevice();
        const auto cut = [this] {
            EXPECT_EQ(FillCount(), kInstances);
            return System().GetFilledScene().temporal.cut;
        };
        const auto eye = Node("Eye").GetComponent<Camera3DComponent>();
        const IntrusivePtr<Camera3DComponent> other = New<Camera3DComponent>();
        Node("Group").AddComponent(other);
        uint64_t last = cut();
        const auto isCut = [&last, &cut] {
            const uint64_t now = cut();
            const bool differs = now != last;
            last = now;
            return differs;
        };

        Node("Eye").FindTransform()->SetPosition({0.0f, 9.0f, 0.0f});
        EXPECT_FALSE(isCut()) << "a camera that moves, however far, is no cut by itself";
        other->CutHistory();
        EXPECT_FALSE(isCut()) << "not the camera of the picture";
        eye->CutHistory();
        EXPECT_TRUE(isCut());
        EXPECT_FALSE(isCut()) << "once a call";

        eye->SetEnabled(false);
        EXPECT_TRUE(isCut()) << "another camera";
        eye->SetEnabled(true);
        EXPECT_TRUE(isCut()) << "and back";
        Node("Eye").RemoveComponent(*eye);
        EXPECT_TRUE(isCut()) << "the camera of the picture left";
    }

    TEST_F(SceneSpatialTest, TheMomentOfThePictureIsTheGameFrameWhichAHeldFrameKeeps) {
        GiveADevice();
        Time& time = CoreManager::GetTime();
        const auto moment = [this] {
            EXPECT_EQ(FillCount(), kInstances);
            return System().GetFilledScene().temporal.frame;
        };

        time.Advance(1.0 / 32);
        const Optional<uint64_t> first = moment();
        time.Hold();
        EXPECT_EQ(moment(), first);
        time.Advance(1.0 / 32);
        EXPECT_NE(moment(), first);
        time.Reset();
    }

    TEST_F(SceneSpatialTest, TheMomentsAreAsFarApartAsTheScreenSawThemWhateverTheTimeScale) {
        using namespace std::chrono_literals;
        constexpr double kFrame = 1.0 / 32;
        constexpr auto kWallFrame = 31250us;
        constexpr double kClockTolerance = 1e-9;
        GiveADevice();
        Time& time = CoreManager::GetTime();
        time.Reset();
        const auto seconds = [this] {
            EXPECT_EQ(FillCount(), kInstances);
            return Require(System().GetFilledScene().temporal.seconds);
        };
        Time::Clock::time_point now{};
        time.TickAt(now);
        double last = seconds();
        const auto passed = [&last, &seconds] {
            const double total = seconds();
            const double since = total - last;
            last = total;
            return since;
        };

        time.TickAt(now += kWallFrame);
        EXPECT_NEAR(passed(), kFrame, kClockTolerance);
        time.Hold(now += kWallFrame);
        EXPECT_EQ(passed(), 0.0) << "a held frame";
        time.SetTimeScale(0.5);
        time.TickAt(now += kWallFrame);
        EXPECT_NEAR(passed(), kFrame, kClockTolerance) << "a slowed game moves half as far between two pictures as far apart";
        time.Reset();
        EXPECT_EQ(passed(), 0.0) << "a game time that was set back";
        time.Advance(kFrame);
        EXPECT_NEAR(passed(), kFrame, kClockTolerance);
        time.Reset();
    }

    TEST_F(SceneSpatialTest, ABlurredPictureAsksForOneMoreFrameAfterTheMotionStops) {
        const auto device = GiveADevice();
        const auto camera = Node("Eye").GetComponent<Camera3DComponent>();
        camera->_tonemap = Tonemap::Aces;
        camera->_motionBlurStrength = 1.0f;
        Time& time = CoreManager::GetTime();
        FrameDemand& demand = CoreManager::GetFrameDemand();
        const auto asks = [this, &device, &time, &demand] {
            const FrameDemand::Clock::time_point now{};
            demand.Reset();
            demand.Configure({.mode = FramePacingMode::OnDemand});
            for (int i = 0; i <= FrameDemand::kSettleFrames; ++i) {  // what a new loop owes
                demand.BeginFrame(now);
                demand.EndFrame();
            }
            demand.BeginFrame(now);
            time.Advance(1.0 / 32);
            device->draws.clear();
            device->NewFrame();
            Draw();
            demand.EndFrame();
            return demand.Plan(now, {}).kind == FramePlanKind::Frame;
        };

        EXPECT_FALSE(asks()) << "the first picture has nothing before it";
        EXPECT_FALSE(asks()) << "nothing moved";
        EXPECT_EQ(std::count_if(device->draws.begin(), device->draws.end(), [](const RecordedDraw& draw) { return draw.pipeline->GetDesc().shader == PoolString(ShaderIds::motionBlurGather); }), 1)
            << "the camera's fields reach the picture";
        Node("Left").FindTransform()->SetPosition({-3.0f, 0.0f, 0.0f});
        EXPECT_TRUE(asks()) << "the picture holds a streak";
        EXPECT_FALSE(asks()) << "the sharp picture after it is the last";
        ASSERT_TRUE(device->errors.empty()) << device->errors.front().c_str();
        time.Reset();
        demand.Reset();
    }

    TEST_F(SceneSpatialTest, AnOriginShiftIsNoMotionAndNoCut) {
        const auto device = GiveADevice();
        const auto camera = Node("Eye").GetComponent<Camera3DComponent>();
        camera->_tonemap = Tonemap::Aces;
        camera->_taa = true;
        Node("Floor").GetComponent<MeshRendererComponent>()->SetEnabled(false);  // it has no transform, so no shift moves it
        Time& time = CoreManager::GetTime();
        const auto movedDraws = [this, &device, &time] {
            time.Advance(1.0 / 32);
            device->draws.clear();
            device->NewFrame();
            Draw();
            return std::count_if(device->draws.begin(), device->draws.end(), [](const RecordedDraw& draw) { return draw.pipeline->GetDesc().shader == PoolString(ShaderIds::objectMotion); });
        };
        movedDraws();
        const uint64_t cut = System().GetFilledScene().temporal.cut;

        const IntrusivePtr<OriginShiftComponent> focus = New<OriginShiftComponent>();
        focus->_shiftDistance = 1.0f;
        Node("Group").AddComponent(focus);
        _manager->UpdateAll();
        ASSERT_NE(GetScene().GetOrigin().x, 0.0) << "the scene was shifted";

        EXPECT_EQ(movedDraws(), 0);
        EXPECT_EQ(System().GetFilledScene().temporal.cut, cut);
        ASSERT_TRUE(device->errors.empty()) << device->errors.front().c_str();
        Node("Left").FindTransform()->SetPosition({-3.0f, 0.0f, 0.0f});
        EXPECT_GT(movedDraws(), 0) << "what does move is drawn";
        time.Reset();
    }

    TEST_F(SceneSpatialTest, AStillAntiAliasedPictureAsksForFramesUntilItSettlesAndAPauseAsksForNone) {
        GiveADevice();
        const auto camera = Node("Eye").GetComponent<Camera3DComponent>();
        camera->_tonemap = Tonemap::Aces;
        camera->_taa = true;
        Time& time = CoreManager::GetTime();
        FrameDemand& demand = CoreManager::GetFrameDemand();
        demand.Reset();
        demand.Configure({.mode = FramePacingMode::OnDemand});
        const FrameDemand::Clock::time_point now{};
        const auto drawnFrames = [this, &time, &demand, &now](bool paused) {
            uint32_t frames = 0;
            do {
                demand.BeginFrame(now);
                if (paused) {
                    time.Hold();
                } else {
                    time.Advance(1.0 / 32);
                }
                Draw();
                demand.EndFrame();
                ++frames;
            } while (demand.Plan(now, {}).kind == FramePlanKind::Frame && frames < 4 * kJitterLength);
            return frames;
        };

        const uint32_t settling = drawnFrames(false);
        EXPECT_GE(settling, kJitterLength) << "a cycle of moments";
        EXPECT_LT(settling, 2 * kJitterLength);

        camera->CutHistory();
        demand.Reset();
        demand.Configure({.mode = FramePacingMode::OnDemand});
        EXPECT_LE(drawnFrames(true), static_cast<uint32_t>(FrameDemand::kSettleFrames) + 1) << "nothing but what a new loop owes";
        time.Reset();
        demand.Reset();
    }

    TEST_F(SceneSpatialTest, TheFocusFollowsItsNodeByTheDepthAlongTheViewAndKeepsTheFieldWhereTheNodeGivesNone) {
        constexpr float kFieldDistance = 3.0f;
        GiveADevice();
        SceneNode& target = Node("Left");  // at (-1, 2, 3), before a camera at (0, 8, 0) that looks down
        target.SetRefId("mark"_intern);
        const auto camera = Node("Eye").GetComponent<Camera3DComponent>();
        camera->_dofAperture = 0.5f;
        camera->_dofFocusDistance = kFieldDistance;
        camera->_dofFocusNode.SetText("mark"_intern);
        const auto focusDistance = [this] {
            Draw();
            return System().GetFilledScene().post.depthOfField.focusDistance;
        };

        EXPECT_NEAR(focusDistance(), 6.0f, kTolerance) << "the depth along the view, not the distance from the camera";
        SceneSpatialSystem& system = System();
        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });

        const auto transform = target.GetComponent<TransformComponent>();
        transform->SetPosition({-2.0f, -2.0f, 0.0f});
        EXPECT_NEAR(focusDistance(), 8.0f, kTolerance) << "a moved node";
        Node("Eye").GetComponent<TransformComponent>()->SetPosition({0.0f, 9.0f, 0.0f});
        EXPECT_NEAR(focusDistance(), 9.0f, kTolerance) << "a moved camera";

        transform->SetPosition({-2.0f, 10.0f, 0.0f});
        EXPECT_EQ(focusDistance(), kFieldDistance) << "a node behind the camera";
        transform->SetPosition({-2.0f, -2.0f, 0.0f});
        camera->_dofFocusNode.SetText("gone"_intern);
        EXPECT_EQ(focusDistance(), kFieldDistance) << "no such node";
    }

    /// A camera with a colour table: the files of the folder are whatever bytes, the decoder of the renderer answers a strip of 16 and counts
    class SceneSpatialLutTest : public SceneSpatialTest {
    protected:
        static constexpr uint32_t kLutSide = 16;

        void SetUp() override {
            SceneSpatialTest::SetUp();
            GiveADevice();
            _renderer->SetImageDecoder([this](Span<const uint8_t>, uint32_t) -> std::expected<PixelBuffer, String> {
                ++_decodes;
                return PixelBuffer{kLutSide * kLutSide, kLutSide, Vector<uint8_t>(size_t{kLutSide} * kLutSide * kLutSide * 4, 7)};
            });
            _camera = Node("Eye").GetComponent<Camera3DComponent>();
        }

        void UseFile(const char* name) {
            _camera->_lutTexture = PoolString::Intern(_folder.Write(name, "bytes"));
        }

        const IntrusivePtr<ITexture>& Lut() {
            return System().GetFilledScene().post.ldr.grade.lut;
        }

        TestTempFolder _folder{"SceneSpatialLut"};
        ScopedContentMount _content{_folder.Root()};
        IntrusivePtr<Camera3DComponent> _camera;
        uint32_t _decodes = 0;
    };

    TEST_F(SceneSpatialLutTest, TheTableIsLoadedOnceOverManyFramesAndAgainForANewPath) {
        UseFile("a.png");
        for (int frame = 0; frame < 3; ++frame) {
            Draw();
        }
        ASSERT_NE(Lut(), nullptr);
        EXPECT_EQ(Lut()->GetWidth(), static_cast<float>(kLutSide * kLutSide));
        EXPECT_EQ(Lut()->GetHeight(), static_cast<float>(kLutSide));
        EXPECT_EQ(_decodes, 1u);
        const IntrusivePtr<ITexture> first = Lut();  // held, so that the next table cannot take its address

        UseFile("b.png");
        Draw();
        Draw();
        EXPECT_EQ(_decodes, 2u);
        ASSERT_NE(Lut(), nullptr);
        EXPECT_NE(Lut(), first);

        _camera->_lutTexture = {};
        Draw();
        EXPECT_EQ(Lut(), nullptr);
        EXPECT_EQ(_decodes, 2u);
    }

    TEST_F(SceneSpatialLutTest, ASteadyFrameWithATableAllocatesNothing) {
        UseFile("a.png");
        Draw();
        SceneSpatialSystem& system = System();

        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });
    }

    TEST_F(SceneSpatialLutTest, ATableThatCannotBeLoadedIsOneErrorNoTableAndTheOtherStepsStillReachThePost) {
        _camera->_fxaa = true;
        _camera->_lutTexture = PoolString::Intern(_folder.PathOf("missing.png"));
        LogRecorder log;

        Draw();
        Draw();
        LogEvent::Flush();

        EXPECT_EQ(Lut(), nullptr);
        EXPECT_TRUE(System().GetFilledScene().post.ldr.fxaa);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Space", "missing.png", "without colour grading"}), 1u);

        UseFile("fixed.png");
        Draw();
        EXPECT_NE(Lut(), nullptr) << "a new path is tried again";
    }

    TEST_F(SceneSpatialTest, ARendererWithNoDeviceDoesNotLookForTheTableOfTheCamera) {
        const IntrusivePtr<Camera3DComponent> camera = Node("Eye").GetComponent<Camera3DComponent>();
        ASSERT_NE(camera, nullptr);
        camera->_lutTexture = "assets/missing_table.png"_intern;
        LogRecorder log;

        Draw();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"missing_table.png"}), 0u);
    }

    TEST_F(SceneSpatialLutTest, ADeviceResetDropsTheTableAndTheNextFrameLoadsItAgain) {
        UseFile("a.png");
        Draw();
        ASSERT_NE(Lut(), nullptr);
        const int32_t held = Lut()->GetRefCount();
        EXPECT_GE(held, 2);

        RenderEvents::DeviceResetEvent::Emit(true);
        EXPECT_NE(Lut(), nullptr) << "the pictures of the targets alone touch nothing of the table";

        RenderEvents::DeviceResetEvent::Emit(false);
        EXPECT_EQ(Lut(), nullptr);

        GiveADevice();
        Draw();
        EXPECT_NE(Lut(), nullptr);
        EXPECT_EQ(_decodes, 2u);
    }

    TEST_F(SceneSpatialTest, ACameraReadsItsTonemapFromContent) {
        constexpr const char* kXml = R"(
<SceneManager><scenes><scene type="Scene" name="Toned"><nodes>
  <node name="Eye"><components><component type="Camera3DComponent" tonemap="Aces" exposure="0.5"/></components></node>
</nodes></scene></scenes></SceneManager>)";
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kXml));
        const IntrusivePtr<SceneManager> manager = LoadTestScenes(deserializer);
        ASSERT_FALSE(deserializer.HasErrors());
        manager->Initialize();

        Scene& scene = Require(manager->GetSceneByName("Toned"_intern));
        const Camera3DComponent& camera = Require(Require(FindNodeBelow(scene.GetRootNode(), "Eye")).GetComponent<Camera3DComponent>());
        EXPECT_EQ(camera._tonemap, Tonemap::Aces);
        EXPECT_EQ(camera._exposure, 0.5f);
    }

    TEST_F(SceneSpatialTest, TheCameraAndTheLightComeFromTheirNodes) {
        GiveADevice();

        Draw();

        const Scene3D& scene = System().GetFilledScene();
        EXPECT_EQ(scene.camera.position, Vec3(0.0f, 8.0f, 0.0f));
        ExpectVecNear(scene.camera.target - scene.camera.position, {0.0f, -1.0f, 0.0f}, kTolerance);
        ExpectVecNear(scene.camera.up, {0.0f, 0.0f, -1.0f}, kTolerance);
        EXPECT_NEAR(scene.camera.fovYRadians, std::numbers::pi_v<float> / 2.0f, kTolerance);
        EXPECT_EQ(scene.camera.nearPlane, 0.5f);
        EXPECT_EQ(scene.camera.farPlane, 50.0f);
        ExpectVecNear(scene.light.direction, {0.0f, -1.0f, 0.0f}, kTolerance);
        EXPECT_EQ(scene.light.color.g, 0);
        EXPECT_EQ(scene.light.intensity, 2.0f);
        EXPECT_EQ(scene.ambient.intensity, 0.5f);
        const DirectionalShadow shadow = Require(scene.light.shadow);
        EXPECT_EQ(shadow.center, Vec3(1.0f, 2.0f, 3.0f));
        EXPECT_EQ(shadow.radius, 7.0f);
        EXPECT_EQ(shadow.resolution, 256u);
        EXPECT_EQ(shadow.bias, 0.1f);

        Node("Sun").SetVisible(false);
        Draw();

        EXPECT_FALSE(scene.light.shadow.has_value()) << "without a light the defaults of Scene3D";
        EXPECT_EQ(scene.light.direction, DirectionalLight{}.direction);
        EXPECT_EQ(scene.ambient.intensity, Ambient{}.intensity);
    }

    TEST_F(SceneSpatialTest, AShadowFollowsTheCameraOnlyWhereTheSunAsksForCascades) {
        SceneSpatialSystem* const system = GetScene("Cascaded").FindSystem<SceneSpatialSystem>();
        ASSERT_NE(system, nullptr);
        const DirectionalShadow cascaded = Require(system->FindLights().light.shadow);

        EXPECT_EQ(cascaded.cascades, 3u);
        EXPECT_EQ(cascaded.distance, 40.0f);
        EXPECT_EQ(Require(System().FindLights().light.shadow).cascades, 0u) << "a file that says nothing keeps the fixed box";
    }

    TEST_F(SceneSpatialTest, TheLightsAreAnsweredWithNoPictureDrawn) {
        const Lights3D lit = System().FindLights();
        EXPECT_EQ(lit.light.color.g, 0);
        EXPECT_EQ(lit.light.intensity, 2.0f);
        EXPECT_EQ(lit.ambient.intensity, 0.5f);

        Node("Sun").SetVisible(false);
        const Lights3D hidden = System().FindLights();
        EXPECT_EQ(hidden.light.intensity, DirectionalLight{}.intensity);
        EXPECT_EQ(hidden.ambient.intensity, Ambient{}.intensity);

        Node("Sun").SetVisible(true);
        Node("Sun").RemoveComponent("DirectionalLightComponent"_intern);
        EXPECT_EQ(System().FindLights().light.intensity, DirectionalLight{}.intensity) << "a removed light is forgotten";

        const Lights3D none = GetScene("Blind").FindSystem<SceneSpatialSystem>()->FindLights();
        EXPECT_EQ(none.light.direction, DirectionalLight{}.direction);
        EXPECT_FALSE(none.light.shadow.has_value());
        EXPECT_EQ(none.ambient.intensity, Ambient{}.intensity);
    }

    TEST_F(SceneSpatialTest, HiddenDisabledAndRemovedNodesLeaveAndKeepTheirMeshWhileTheyAreThere) {
        const auto device = GiveADevice();
        ASSERT_EQ(FillCount(), kInstances);
        const uint32_t buffers = device->buffersCreated;
        SceneNode& group = Node("Group");

        group.SetVisible(false);
        EXPECT_EQ(FillCount(), 1u) << "the nodes below go with it";
        group.SetVisible(true);
        group.SetEditorFlags(EditorFlags::Hidden);
        EXPECT_EQ(FillCount(), 1u);
        group.SetEditorFlags(EditorFlags::None);
        Node("Left").GetComponent<MeshRendererComponent>()->SetEnabled(false);
        EXPECT_EQ(FillCount(), 3u);
        Node("Left").GetComponent<MeshRendererComponent>()->SetEnabled(true);
        EXPECT_EQ(FillCount(), kInstances);
        EXPECT_EQ(device->buffersCreated, buffers) << "a hidden mesh is not made again";

        group.RemoveChild(&Node("Left"));
        EXPECT_EQ(FillCount(), 3u);
        Node("Right").RemoveComponent("MeshRendererComponent"_intern);
        EXPECT_EQ(FillCount(), 1u);
    }

    TEST_F(SceneSpatialTest, AChangedShapeIsMadeAnewAndTheOldMeshGoesAfterTheGpu) {
        const auto device = GiveADevice();
        ASSERT_EQ(FillCount(), kInstances);
        const uint32_t buffers = device->buffersCreated;
        const uint32_t waited = _renderer->waitIdleCalls;
        const auto floor = Node("Floor").GetComponent<MeshRendererComponent>();

        floor->_size.x = 4.0f;  // as the generic inspector writes it: no setter, no hook
        EXPECT_EQ(FillCount(), kInstances);

        EXPECT_GT(device->buffersCreated, buffers);
        EXPECT_GT(_renderer->waitIdleCalls, waited);

        const uint32_t afterTheChange = device->buffersCreated;
        floor->_size.x = 9.0f;
        EXPECT_EQ(FillCount(), kInstances);
        EXPECT_GT(device->buffersCreated, afterTheChange) << "nobody used the first one, so it was dropped";

        floor->_size.x = -1.0f;
        EXPECT_EQ(FillCount(), kInstances - 1) << "a size that is not positive has nothing to draw";
    }

    TEST_F(SceneSpatialTest, ASteadyFrameMakesNothingAndItsFillAllocatesNothing) {
        const auto device = GiveADevice();
        Draw();
        const uint32_t buffers = device->buffersCreated;
        const uint32_t depthTextures = device->depthTexturesCreated;
        const uint32_t waited = _renderer->waitIdleCalls;
        device->NewFrame();
        Draw();

        EXPECT_EQ(device->buffersCreated, buffers);
        EXPECT_EQ(device->depthTexturesCreated, depthTextures);
        EXPECT_EQ(_renderer->waitIdleCalls, waited);
        SceneSpatialSystem& system = System();
        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });
    }

    TEST_F(SceneSpatialTest, ARendererWithoutThreeDIsNamedOnceAndTheTwoDGoesOn) {
        LogRecorder log;

        for (int frame = 0; frame < 3; ++frame) {
            Draw();
            EXPECT_FALSE(_renderer->calls.empty());
        }
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Space", "cannot draw in 3D", "the recording renderer has no GPU device set"}), 1u);
    }

    TEST_F(SceneSpatialTest, AFailingRenderIsNamedOnce) {
        const auto device = GiveADevice();
        LogRecorder log;
        Node("Sun").GetComponent<DirectionalLightComponent>()->_shadowRadius = 0.0f;

        Draw();
        Draw();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"cannot draw in 3D", "radius"}), 1u);
        EXPECT_TRUE(device->draws.empty());
        EXPECT_FALSE(_renderer->calls.empty());
    }

    TEST_F(SceneSpatialTest, BehindAHeadlessWindowTheMissingDeviceIsOneInfoLine) {
        CoreManager::GetMainWindowManager().SetMainWindow(New<HeadlessWindow>());
        LogRecorder log;

        for (int frame = 0; frame < 3; ++frame) {
            Draw();
        }
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Info, {"Space", "cannot draw in 3D", "the recording renderer has no GPU device set"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"cannot draw in 3D"}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"cannot draw in 3D"}), 0u);
    }

    TEST_F(SceneSpatialTest, BehindAWindowThatIsNotHeadlessTheMissingDeviceIsAnError) {
        CoreManager::GetMainWindowManager().SetMainWindow(New<RecordingTextWindow>());
        LogRecorder log;

        Draw();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Space", "cannot draw in 3D"}), 1u);
    }

    TEST_F(SceneSpatialTest, AFailingRenderStaysAnErrorBehindAHeadlessWindow) {
        CoreManager::GetMainWindowManager().SetMainWindow(New<HeadlessWindow>());
        const auto device = GiveADevice();
        LogRecorder log;
        Node("Sun").GetComponent<DirectionalLightComponent>()->_shadowRadius = 0.0f;

        Draw();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"cannot draw in 3D", "radius"}), 1u);
    }

    TEST_F(SceneSpatialTest, WithoutACameraThereIsNoPassAndOneWarning) {
        const auto device = GiveADevice();
        LogRecorder log;

        Draw("Blind");
        Draw("Blind");
        LogEvent::Flush();

        EXPECT_TRUE(device->commands.empty());
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Blind", "Camera3DComponent"}), 1u);
    }

    TEST_F(SceneSpatialTest, ATwoDSceneAsksNothingAndMakesNoSystem) {
        const auto device = GiveADevice();

        Draw("Flat");

        EXPECT_EQ(GetScene("Flat").FindSystem<SceneSpatialSystem>(), nullptr);
        EXPECT_EQ(_renderer->deviceAsks, 0u);
        EXPECT_TRUE(device->commands.empty());
        EXPECT_FALSE(_renderer->calls.empty());
    }

    TEST_F(SceneSpatialTest, AnotherRendererAndTheCleanUpReleaseEverything) {
        const auto first = GiveADevice();
        Draw();

        UseNewRenderer();
        const auto second = GiveADevice();
        Draw();

        EXPECT_EQ(first->GetRefCount(), 1) << "nothing holds the old device";
        EXPECT_EQ(second->draws.size(), first->draws.size());
        EXPECT_TRUE(second->errors.empty());
        const int32_t held = second->GetRefCount();
        const uint32_t waited = _renderer->waitIdleCalls;
        const size_t drawn = second->draws.size();

        ApplicationEvents::ApplicationCleanUpEvent::Emit();

        EXPECT_LT(second->GetRefCount(), held);
        EXPECT_GT(_renderer->waitIdleCalls, waited);
        Draw();
        EXPECT_EQ(second->draws.size(), drawn);
    }

    TEST_F(SceneSpatialTest, AResetDeviceDropsEverythingAndTheNextDrawMakesItOnTheNewOne) {
        const auto lost = GiveADevice();
        const int32_t heldByTheRenderer = lost->GetRefCount();
        Draw();
        ASSERT_GT(lost->GetRefCount(), heldByTheRenderer);

        RenderEvents::DeviceResetEvent::Emit(true);
        EXPECT_GT(lost->GetRefCount(), heldByTheRenderer) << "the pictures of the targets alone leave the meshes and pipelines";

        RenderEvents::DeviceResetEvent::Emit(false);
        EXPECT_EQ(lost->GetRefCount(), heldByTheRenderer) << "nothing made on the device is held";

        // The renderer is the same one, with a device of the new context
        const auto made = GiveADevice();
        Draw();
        EXPECT_EQ(lost->GetRefCount(), 1) << "only the test holds it";
        EXPECT_EQ(made->draws.size(), lost->draws.size());
        EXPECT_TRUE(made->errors.empty());
    }

}  // namespace BECore::Tests
