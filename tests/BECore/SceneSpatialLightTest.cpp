#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Quat.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/PointLightComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpotLightComponent.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/MathTestSupport.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-5f;

        // The point lamp is under a moved and scaled parent; the spot is turned to look down
        constexpr const char* kLampsXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Lamps"><nodes>
    <node name="Eye"><components>
      <component type="TransformComponent" z="8"/><component type="Camera3DComponent"/>
    </components></node>
    <node name="Floor"><components><component type="MeshRendererComponent" shape="Plane"/></components></node>
    <node name="Rig"><components><component type="TransformComponent" x="1" y="2" z="3" scaleX="2" scaleY="2" scaleZ="2"/></components><children>
      <node name="Bulb"><components>
        <component type="TransformComponent" x="0.5"/>
        <component type="PointLightComponent" intensity="3" range="4"><color r="255" g="128" b="0" a="255"/></component>
      </components></node>
    </children></node>
    <node name="Torch"><components>
      <component type="TransformComponent" y="5"><rotation x="-0.70710678" y="0" z="0" w="0.70710678"/></component>
      <component type="SpotLightComponent" intensity="6" range="9" innerAngle="20" outerAngle="90"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        float Radians(float degrees) {
            return degrees * std::numbers::pi_v<float> / 180.0f;
        }

    }  // namespace

    class SceneSpatialLightTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<RecordingRenderer>();
            _renderer->SetGpuDevice(New<RecordingGpuDevice>());
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            Load(kLampsXml);
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        void Load(StringView xml) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            ASSERT_NE(GetScene().FindSystem<SceneSpatialSystem>(), nullptr);
        }

        Scene& GetScene() const {
            return *_manager->GetSceneByName("Lamps"_intern);
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        /// The lamps made it as the scene loaded
        SceneSpatialSystem& System() const {
            return *GetScene().FindSystem<SceneSpatialSystem>();
        }

        /// The local lights of the next picture
        const Vector<LocalLight>& Fill() {
            EXPECT_TRUE(System().Fill(*_renderer));
            return System().GetFilledScene().localLights;
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SceneSpatialLightTest, ALampStandsAndShinesAsItsNodeSays) {
        const Vector<LocalLight>& lamps = Fill();
        ASSERT_EQ(lamps.size(), 2u);
        const LocalLight& bulb = lamps[0];
        EXPECT_EQ(bulb.position, Vec3(2.0f, 2.0f, 3.0f));
        EXPECT_EQ(bulb.range, 4.0f) << "world units, not scaled with the node";
        EXPECT_EQ(bulb.intensity, 3.0f);
        EXPECT_EQ(bulb.color.g, 128);
        EXPECT_FALSE(bulb.cone.has_value());
        const LocalLight& torch = lamps[1];
        EXPECT_EQ(torch.position, Vec3(0.0f, 5.0f, 0.0f));
        const SpotCone cone = Require(torch.cone);
        ExpectVecNear(cone.direction, {0.0f, -1.0f, 0.0f}, kTolerance);
        EXPECT_NEAR(cone.innerAngleRadians, Radians(20.0f), kTolerance);
        EXPECT_NEAR(cone.outerAngleRadians, Radians(90.0f), kTolerance);

        Node("Rig").FindTransform()->SetPosition({-1.0f, 0.0f, 0.0f});
        Node("Torch").FindTransform()->SetRotation(Quat::FromAxisAngle({0.0f, 1.0f, 0.0f}, Radians(90.0f)));
        Fill();

        EXPECT_EQ(lamps[0].position, Vec3(0.0f, 0.0f, 0.0f));
        ExpectVecNear(Require(lamps[1].cone).direction, {-1.0f, 0.0f, 0.0f}, kTolerance);
    }

    TEST_F(SceneSpatialLightTest, HiddenDisabledAndRemovedLampsLeaveThePicture) {
        ASSERT_EQ(Fill().size(), 2u);

        Node("Rig").SetVisible(false);
        ASSERT_EQ(Fill().size(), 1u) << "the nodes below go with it";
        EXPECT_TRUE(Fill()[0].cone.has_value());
        Node("Rig").SetVisible(true);
        Node("Torch").GetComponent<SpotLightComponent>()->SetEnabled(false);
        ASSERT_EQ(Fill().size(), 1u);
        EXPECT_FALSE(Fill()[0].cone.has_value());
        Node("Torch").GetComponent<SpotLightComponent>()->SetEnabled(true);
        EXPECT_EQ(Fill().size(), 2u);

        Node("Torch").RemoveComponent("SpotLightComponent"_intern);
        EXPECT_EQ(Fill().size(), 1u);
        Node("Rig").RemoveChild(&Node("Bulb"));
        EXPECT_TRUE(Fill().empty());
    }

    TEST_F(SceneSpatialLightTest, ASteadyFillWithLampsAllocatesNothing) {
        SceneSpatialSystem& system = System();
        ASSERT_EQ(Fill().size(), 2u);
        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });
    }

    TEST_F(SceneSpatialLightTest, ASavedSceneKeepsItsLamps) {
        XmlSerializer serializer;
        _manager->Serialize(serializer);
        const String saved = serializer.SaveToString();
        _manager.Reset();
        ASSERT_NO_FATAL_FAILURE(Load(saved));

        const Vector<LocalLight>& lamps = Fill();
        ASSERT_EQ(lamps.size(), 2u);
        EXPECT_EQ(lamps[0].range, 4.0f);
        EXPECT_EQ(lamps[0].intensity, 3.0f);
        EXPECT_EQ(lamps[0].color.g, 128);
        EXPECT_EQ(lamps[1].intensity, 6.0f);
        const SpotCone cone = Require(lamps[1].cone);
        EXPECT_NEAR(cone.innerAngleRadians, Radians(20.0f), kTolerance);
        EXPECT_NEAR(cone.outerAngleRadians, Radians(90.0f), kTolerance);
    }

    TEST_F(SceneSpatialLightTest, ACheckOfContentNamesARangeAndAnglesThatDoNotWork) {
        const auto torch = Node("Torch").GetComponent<SpotLightComponent>();
        const auto fieldsOfProblems = [this, &torch] {
            ComponentProblems problems;
            torch->ReportProblems(Node("Torch"), problems);
            String fields;
            for (const ComponentProblem& problem : problems.GetAll()) {
                fields += problem.field;
                fields += ' ';
            }
            return fields;
        };
        EXPECT_EQ(fieldsOfProblems(), "");

        torch->_range = 0.0f;
        torch->_innerAngle = 0.0f;
        torch->_outerAngle = 180.0f;
        EXPECT_EQ(fieldsOfProblems(), "range innerAngle outerAngle ");

        torch->_range = 1.0f;
        torch->_innerAngle = 50.0f;
        torch->_outerAngle = 40.0f;
        EXPECT_EQ(fieldsOfProblems(), "innerAngle ");
    }

}  // namespace BECore::Tests
