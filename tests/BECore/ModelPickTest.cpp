#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelPickBounds.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/PointerTarget3DComponent.h>
#include <BECore/Scene/Spatial/SceneClickControl.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/MathTestSupport.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/UIInputEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMount = "test_picked_models";
        constexpr Vec2 kOutput{800.0f, 600.0f};
        constexpr float kEyeHeight = 1.0f;
        constexpr float kEyeDistance = 6.0f;

        // Looks along -Z at the middle of the sample's bar, with a vertical angle of 90 degrees
        constexpr const char* kEye = R"(<node name="Eye"><components>
            <component type="TransformComponent" y="1" z="6"/><component type="Camera3DComponent" fovYDegrees="90" nearPlane="1" farPlane="50"/>
        </components></node>)";

        constexpr const char* kHero = R"(<node name="Hero"><components>
            <component type="TransformComponent"/><component type="ModelRendererComponent" model="test_picked_models/sample_rig.glb"/>
            <component type="Clickable3DComponent" actionName="Hero"/>
        </components></node>)";

        /// A point of the bar that only the rest pose fills, and one that only the clip `bend` at its end does
        constexpr Vec3 kAboveTheBar{0.0f, 1.8f, 0.0f};
        constexpr Vec3 kBesideTheBar{-0.8f, 1.0f, 0.0f};
        constexpr Vec3 kLowOnTheBar{0.0f, 0.6f, 0.0f};

        /// Where the camera of kEye shows the point @p world of the plane z = 0
        Vec2 PixelOf(const Vec3& world) {
            const float pixelsPerUnit = kOutput.y * 0.5f / kEyeDistance;
            return {kOutput.x * 0.5f + world.x * pixelsPerUnit, kOutput.y * 0.5f - (world.y - kEyeHeight) * pixelsPerUnit};
        }

        String BoxNode(StringView name, const Vec3& position, const Vec3& size) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}"/>)"
                          R"(<component type="MeshRendererComponent"><size x="{}" y="{}" z="{}"/></component></components></node>)",
                          name, position.x, position.y, position.z, size.x, size.y, size.z);
        }

    }  // namespace

    /// The folder of the sample model is mounted; no renderer here has a GPU device, which a pick does not need
    class ModelPickTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kMount), AbsoluteNormalPath(Path(__FILE__).Parent() / "ModelData")));
            _renderer = New<RecordingRenderer>();
            _renderer->width = kOutput.x;
            _renderer->height = kOutput.y;
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            RegisterSceneClickControl(_service, [this] { return _manager ? _manager->GetActiveScene() : nullptr; });
        }

        void TearDown() override {
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kMount));
        }

        /// A drawn scene of the camera of kEye and @p nodes
        void Load(StringView nodes) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(Format(R"(<SceneManager><scenes><scene type="Scene" name="Stage"><nodes>{}{}</nodes></scene></scenes></SceneManager>)", kEye, nodes)));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            _manager->DrawAll();
            ASSERT_TRUE(_manager->GetActiveScene() && _manager->GetActiveScene()->FindSystem<SceneSpatialSystem>());
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(Require(_manager->GetActiveScene()).GetRootNode(), name));
        }

        SceneSpatialSystem& System() const {
            return *_manager->GetActiveScene()->FindSystem<SceneSpatialSystem>();
        }

        /// The name of the node whose mesh or model is picked at the point @p world of the plane z = 0, empty for none
        StringView PickedAt(const Vec3& world) const {
            const Optional<SpatialHit> hit = System().PickAt(PixelOf(world));
            return hit ? hit->component->GetNode().GetName().ToStringView() : StringView{};
        }

        /// Puts the model of the node @p name into the end of the clip `bend`
        void Bend(StringView name) const {
            const auto component = Node(name).GetComponent<ModelRendererComponent>();
            ASSERT_TRUE(component && component->GetModel());
            const ModelData& model = component->GetModel()->GetData();
            ModelPose pose;
            ResetToRest(model, pose);
            for (const ModelClip& clip : model.clips) {
                if (clip.name == "bend"_intern) {
                    SampleClip(clip, clip.duration, pose);
                }
            }
            component->SetPose(pose);
        }

        ControlReply Click(StringView path) {
            return CallControlText(_service, ++_nextId, "scene_click", Format(R"({{"node":"{}"}})", path));
        }

        ControlService _service;
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
        int64_t _nextId = 0;
    };

    TEST_F(ModelPickTest, AJointsBoxHoldsTheVerticesItMovesAndOnlyTheNamedJointsHaveOne) {
        ModelData model;
        ModelPrimitive primitive;
        primitive.mesh.vertices.resize(3);
        primitive.mesh.vertices[0].position = {0.0f, 0.0f, 0.0f};
        primitive.mesh.vertices[1].position = {1.0f, 2.0f, 0.0f};
        primitive.mesh.vertices[2].position = {-1.0f, 4.0f, 3.0f};
        primitive.mesh.indices = {0, 1, 2};
        primitive.influences = {{{5, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}}, {{5, 2, 0, 0}, {0.5f, 0.5f, 0.0f, 0.0f}}, {{2, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}}};
        model.meshes.push_back(ModelMesh{{primitive}, {}});

        const ModelMeshBounds bounds = ComputeMeshBounds(model);

        const ModelPrimitiveBounds& made = At(At(bounds, 0), 0);
        EXPECT_EQ(made.rest.min, Vec3(-1.0f, 0.0f, 0.0f));
        EXPECT_EQ(made.rest.max, Vec3(1.0f, 4.0f, 3.0f));
        // Joint 0 fills only slots of weight 0
        ASSERT_EQ(made.joints.size(), 2u);
        EXPECT_EQ(made.joints[0].joint, 5u);
        EXPECT_EQ(made.joints[0].bounds.max, Vec3(1.0f, 2.0f, 0.0f));
        EXPECT_EQ(made.joints[1].joint, 2u);
        EXPECT_EQ(made.joints[1].bounds.min, Vec3(-1.0f, 2.0f, 0.0f));
    }

    TEST_F(ModelPickTest, AModelIsHitInThePoseItHas) {
        ASSERT_NO_FATAL_FAILURE(Load(kHero));

        EXPECT_EQ(PickedAt(kAboveTheBar), "Hero");
        EXPECT_EQ(PickedAt(kBesideTheBar), "");
        EXPECT_EQ(PickedAt(kLowOnTheBar), "Hero");

        ASSERT_NO_FATAL_FAILURE(Bend("Hero"));

        EXPECT_EQ(PickedAt(kAboveTheBar), "");
        EXPECT_EQ(PickedAt(kBesideTheBar), "Hero");
        EXPECT_EQ(PickedAt(kLowOnTheBar), "Hero");
    }

    TEST_F(ModelPickTest, AModelGoesWhereItsNodeDoes) {
        ASSERT_NO_FATAL_FAILURE(Load(kHero));

        Require(Node("Hero").FindTransform()).SetPosition({2.0f, 0.0f, 0.0f});

        EXPECT_EQ(PickedAt(kLowOnTheBar), "");
        EXPECT_EQ(PickedAt(kLowOnTheBar + Vec3{2.0f, 0.0f, 0.0f}), "Hero");
    }

    TEST_F(ModelPickTest, TheNearerOfAMeshAndAModelCoversTheOther) {
        // A small box in front of the bar and a wall behind it
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kHero, BoxNode("Front", {0.0f, 0.87f, 2.0f}, {0.2f, 0.2f, 0.2f}), BoxNode("Wall", {0.0f, 1.0f, -3.0f}, {8.0f, 8.0f, 0.5f}))));

        EXPECT_EQ(PickedAt(Vec3{0.0f, 0.8f, 0.0f}), "Front");
        EXPECT_EQ(PickedAt(kAboveTheBar), "Hero");
        EXPECT_EQ(PickedAt(kBesideTheBar), "Wall");
    }

    TEST_F(ModelPickTest, ATargetOnTheNodeOrAboveItTakesAModel) {
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"({}<node name="Team"><components><component type="Clickable3DComponent" actionName="Team"/></components><children>
            <node name="Member"><components><component type="TransformComponent" x="3"/>
            <component type="ModelRendererComponent" model="test_picked_models/sample_rig.glb"/></components></node></children></node>)",
                                            kHero)));
        const Vec3 member = kLowOnTheBar + Vec3{3.0f, 0.0f, 0.0f};
        const auto targetNodeAt = [this](const Vec3& world) {
            const PointerTarget3DComponent* const target = System().FindTargetAt(PixelOf(world));
            return target != nullptr ? target->GetNode().GetName().ToStringView() : StringView{};
        };

        EXPECT_EQ(targetNodeAt(kLowOnTheBar), "Hero");
        EXPECT_EQ(targetNodeAt(member), "Team");
    }

    TEST_F(ModelPickTest, SceneClickClicksAModelNode) {
        ASSERT_NO_FATAL_FAILURE(Load(kHero));
        const ActionLog actions;

        const ControlReply reply = Click("Hero");

        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(StringOf(reply.Result(), "takenBy"), "node");
        ASSERT_EQ(actions.Total(), 1u);
        EXPECT_EQ(actions.All().front().action, "Hero"_intern);
    }

    TEST_F(ModelPickTest, SceneClickSaysThatAModelCovers) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kHero, BoxNode("Pea", {0.0f, 0.6f, -1.0f}, {0.05f, 0.05f, 0.05f}))));

        const ControlReply reply = Click("Pea");

        EXPECT_EQ(reply.ErrorCode(), "not_clickable") << reply.Text().data();
        EXPECT_NE(reply.ErrorMessage().find("covered: the model of node 'Hero'"), String::npos) << reply.ErrorMessage().c_str();
    }

    TEST_F(ModelPickTest, APickAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(kHero));
        const SceneSpatialSystem& system = System();
        ASSERT_TRUE(system.PickAt(PixelOf(kLowOnTheBar)));
        ASSERT_NO_FATAL_FAILURE(Bend("Hero"));

        ExpectNoAllocations([&] { EXPECT_TRUE(system.PickAt(PixelOf(kBesideTheBar))); });
    }

}  // namespace BECore::Tests
