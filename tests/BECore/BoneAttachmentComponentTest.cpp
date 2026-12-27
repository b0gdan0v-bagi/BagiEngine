// A node with a BoneAttachmentComponent follows a joint of a model: after the animators, in one frame with the ropes, and a body below it is
// driven by it.

#include <BECore/Physics/PhysicsRopeTestSupport.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <BECore/Scene/Spatial/BoneAttachmentComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Events/ModelEvents.h>
#include <Events/SceneEvents.h>

namespace BECore::Tests {

    namespace {

        constexpr float kPlaceTolerance = 1.0e-3f;

        /// A joint `arm` at (0, 1, 0) that the clip `wave` turns about Z by 90 degrees in 4 s, with a joint `hand` 0.5 m along it that goes 1 m
        /// farther, and three joints `j0` to `j2` along X, 0.25 m apart, that no clip moves
        Vector<uint8_t> ArmGlb() {
            GlbBuilder builder;
            const uint32_t times = builder.Accessor<float>("SCALAR", {0.0f, 4.0f});
            const uint32_t turns = builder.Accessor<float>("VEC4", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.70710678f, 0.70710678f});
            const uint32_t places = builder.Accessor<float>("VEC3", {0.5f, 0.0f, 0.0f, 1.5f, 0.0f, 0.0f});
            return builder.Build(Format(R"("nodes":[{{"name":"rig","children":[1,3,4,5]}},{{"name":"arm","translation":[0,1,0],"children":[2]}},{{"name":"hand","translation":[0.5,0,0]}},)"
                                        R"({{"name":"j0"}},{{"name":"j1","translation":[0.25,0,0]}},{{"name":"j2","translation":[0.5,0,0]}}],)"
                                        R"("animations":[{{"name":"wave","samplers":[{{"input":{},"output":{}}},{{"input":{},"output":{}}}],)"
                                        R"("channels":[{{"sampler":0,"target":{{"node":1,"path":"rotation"}}}},{{"sampler":1,"target":{{"node":2,"path":"translation"}}}}]}}])",
                                        times, turns, times, places));
        }

        /// A node @p name with the transform attributes @p attributes that shows the model, with @p components beside it
        String Model(StringView name, StringView attributes = {}, StringView components = R"(<component type="AnimatorComponent" clip="wave"/>)") {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" {}/>
                <component type="ModelRendererComponent" model="physics_models/arm.glb" exactBounds="true"/>{}</components></node>)",
                          name, attributes, components);
        }

        /// A node @p name that follows the joint @p joint of the node @p target, with the elements @p fields of the component and @p children below
        String Follower(StringView name, StringView target, StringView joint, StringView fields = {}, StringView children = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent"/>
                <component type="BoneAttachmentComponent" node="{}" joint="{}">{}</component></components><children>{}</children></node>)",
                          name, target, joint, fields, children);
        }

        class BoneAttachmentTest : public PhysicsModelScene3DTest {
        protected:
            void SetUp() override {
                PhysicsModelScene3DTest::SetUp();
                const Vector<uint8_t> file = ArmGlb();
                WriteModel("arm.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));
            }

            /// The matrix of the node @p joint of the model on @p node, from its space to that of the scene
            Mat4 JointMatrix(StringView node, StringView joint) const {
                const ModelRendererComponent& renderer = Component<ModelRendererComponent>(node);
                const uint32_t index = Require(FindNode(Require(renderer.GetModel()).GetData(), PoolString::Intern(joint)));
                return GetSpatialWorld(Node(node)) * renderer.GetNodeMatrices()[index];
            }

            Vec3 JointPlace(StringView node, StringView joint) const {
                return JointMatrix(node, joint).Column(3).XYZ();
            }

            Vec3 PlaceOf(StringView node) const {
                return GetSpatialWorld(Node(node)).Column(3).XYZ();
            }

            Vec3 AxisOf(StringView node, const Vec3& axis) const {
                return GetSpatialWorld(Node(node)).TransformDirection(axis).Normalized();
            }
        };

    }  // namespace

    TEST_F(BoneAttachmentTest, FollowsAnAnimatedJointUnderATurnedAndScaledParent) {
        // The parent is turned by 90 degrees about Y and twice as large, the model turned about X and half as large
        constexpr StringView kTable = R"(<node name="Table"><components><component type="TransformComponent" x="1" scaleX="2" scaleY="2" scaleZ="2">
            <rotation x="0" y="0.70710678" z="0" w="0.70710678"/></component></components><children>{}</children></node>)";
        const String follower = Follower("Cup", "Player", "hand", R"(<offset x="0.2" y="0.1" z="0"/><rotation x="0.70710678" y="0" z="0" w="0.70710678"/>)");
        const String model = Format(R"(<node name="Player"><components><component type="TransformComponent" y="1" scaleX="0.5" scaleY="0.5" scaleZ="0.5">
            <rotation x="0.38268343" y="0" z="0" w="0.92387953"/></component><component type="ModelRendererComponent" model="physics_models/arm.glb"/>
            <component type="AnimatorComponent" clip="wave"/></components></node>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", Format(kTable, follower), model)));

        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            Step();
            const Mat4 joint = JointMatrix("Player", "hand");
            ASSERT_LT(Distance(PlaceOf("Cup"), joint.TransformPoint({0.2f, 0.1f, 0})), kPlaceTolerance) << i;
            // The pin's quarter turn about X takes the joint's Z into the node's Y
            ASSERT_LT(Distance(AxisOf("Cup", {1, 0, 0}), joint.TransformDirection({1, 0, 0}).Normalized()), kPlaceTolerance) << i;
            ASSERT_LT(Distance(AxisOf("Cup", {0, 1, 0}), joint.TransformDirection({0, 0, 1}).Normalized()), kPlaceTolerance) << i;
        }
        EXPECT_GT(Distance(PlaceOf("Cup"), Component<TransformComponent>("Cup").GetPosition()), 0.5f) << "the local place is that under the parent";
        EXPECT_EQ(Component<TransformComponent>("Cup").GetScale(), (Vec3{1, 1, 1}));
    }

    TEST_F(BoneAttachmentTest, AMissingNodeOrJointIsSaidOnceFoundAndLeavesTheNode) {
        const String lost = Follower("Lost", "Nobody", "hand");
        const String limp = Follower("Limp", "Player", "tail");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", Model("Player"), lost, limp, Follower("Self", "Self", "hand"))));
        LogRecorder log;
        Step(3);
        LogEvent::Flush();

        EXPECT_EQ(PlaceOf("Lost"), (Vec3{}));
        EXPECT_EQ(PlaceOf("Limp"), (Vec3{}));
        EXPECT_EQ(log.Count(LogLevel::Error, {"Lost", "names no node"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Limp", "names no joint"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Self", "the node itself"}), 1u);
        const ContentFindings findings = Validate();
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Lost", "node", "names no node"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Limp", "joint", "names no joint"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Self", "node", "the node itself"), 1u);
    }

    TEST_F(BoneAttachmentTest, ASwitchedOffOrRemovedOneMovesNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", Model("Player"), Follower("Cup", "Player", "hand"))));
        Step();
        const Vec3 held = PlaceOf("Cup");

        Component<BoneAttachmentComponent>("Cup").SetEnabled(false);
        Step(kStepsPerSecond);
        EXPECT_EQ(PlaceOf("Cup"), held);
        EXPECT_GT(Distance(JointPlace("Player", "hand"), held), 0.1f);

        Component<BoneAttachmentComponent>("Cup").SetEnabled(true);
        Step();
        EXPECT_LT(Distance(PlaceOf("Cup"), JointPlace("Player", "hand")), kPlaceTolerance);

        Node("Cup").RemoveComponent("BoneAttachmentComponent"_intern);
        const Vec3 left = PlaceOf("Cup");
        Step(kStepsPerSecond);
        EXPECT_EQ(PlaceOf("Cup"), left);
    }

    TEST_F(BoneAttachmentTest, AKinematicChildIsDrivenIntoABallAndARope) {
        constexpr StringView kPaddle = R"(<node name="Paddle"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Kinematic"/>
            <component type="SphereColliderComponent" radius="0.2"/></components></node>)";
        // The hand goes from (0.5, 1, 0) up and to the left on a circle that widens: at 45 degrees it is at (0.71, 1.71, 0)
        constexpr StringView kBallNode = R"(<node name="Ball"><components><component type="TransformComponent" x="0.75" y="1.5"/>
            <component type="RigidBodyComponent" gravityScale="0"/><component type="SphereColliderComponent" radius="0.1"/></components></node>)";
        const String rope = Format("{}{}{}", Peg("Left", 0, 1.6f), Peg("Right", 1.6f, 1.6f), Rope("Left", "Right", R"(length="1.62" radius="0.02" segments="16")"));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld3D, Model("Player"), Follower("Hand", "Player", "hand", {}, kPaddle), kBallNode, rope)));

        Step(2 * kStepsPerSecond);

        EXPECT_GT(Distance(PlaceOf("Ball"), {0.75f, 1.5f, 0}), 0.1f) << "pushed by the body the hand carries";
        float highest = 0.0f;
        for (const Vec3& particle : Component<RopeComponent>("Rope").GetParticles()) {
            EXPECT_GT(Distance(particle, PlaceOf("Paddle")), 0.2f - kPlaceTolerance);
            highest = eastl::max(highest, particle.y);
        }
        EXPECT_GT(highest, 1.65f) << "the rope lies over the body, above its pins";
    }

    TEST_F(BoneAttachmentTest, FollowsInTheSameFrameAJointARopeDrivesAndCarriesAPinOfThatRope) {
        constexpr StringView kRope = R"(<component type="RopeComponent"><start node="Hand"/><joints><item value="j0"/><item value="j1"/><item value="j2"/></joints></component>)";
        const String rope = Model("Rope", R"(y="2")", kRope);
        const String hose = Follower("Tip", "Rope", "j2");
        const String hand = Follower("Hand", "Player", "hand");
        // The order of the systems of the scene, and so of their handlers, follows from who is attached first
        for (const bool worldFirst : {true, false}) {
            SCOPED_TRACE(worldFirst);
            const String nodes = Format("{}{}{}{}", Model("Player"), hand, rope, hose);
            ASSERT_NO_FATAL_FAILURE(Load(worldFirst ? Format("{}{}", kWorld3D, nodes) : Format("{}{}", nodes, kWorld3D)));

            for (int i = 0; i < kStepsPerSecond / 2; ++i) {
                Step();
                ASSERT_LT(Distance(JointPlace("Rope", "j0"), JointPlace("Player", "hand")), kPlaceTolerance) << i;
                ASSERT_LT(Distance(PlaceOf("Tip"), JointPlace("Rope", "j2")), kPlaceTolerance) << i;
            }
        }
    }

    TEST_F(BoneAttachmentTest, FollowsWhatThePathNamesAfterTheTreeChanged) {
        const String group = Format(R"(<node name="Group"><components><component type="TransformComponent"/></components><children>{}</children></node>)", Model("Player", R"(x="1")", ""));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", group, Model("Spare", R"(x="3")", ""), Model("Third", R"(x="5")", ""), Follower("Cup", "Group/Player", "hand"))));
        Scene& scene = Main();
        SceneNode& holder = Node("Group");
        const IntrusivePtr<SceneNode> first = holder.GetChildren().front();
        const auto child = [&](StringView name) {
            const auto found = eastl::find_if(scene.GetRootNode().GetChildren().begin(), scene.GetRootNode().GetChildren().end(),
                                              [name](const IntrusivePtr<SceneNode>& node) { return node->GetName().ToStringView() == name; });
            return *found;
        };
        const auto isOn = [this](float x) { return std::abs(PlaceOf("Cup").x - (x + 0.5f)) < kPlaceTolerance; };
        Step();
        ASSERT_TRUE(isOn(1.0f));
        const IntrusivePtr<SceneNode> spare = child("Spare");
        const IntrusivePtr<SceneNode> third = child("Third");

        // Reparent: away and a node of another parent in its place
        ASSERT_TRUE(scene.MoveNode(*first, nullptr));
        ASSERT_TRUE(scene.MoveNode(*spare, &holder));
        spare->SetName("Player"_intern);
        Step();
        EXPECT_TRUE(isOn(3.0f)) << "reparented and renamed";

        spare->SetName("Spare"_intern);
        ASSERT_TRUE(scene.MoveNode(*third, &holder));
        third->SetName("Player"_intern);
        Step();
        EXPECT_TRUE(isOn(5.0f)) << "renamed";

        spare->SetName("Player"_intern);
        Step();
        EXPECT_TRUE(isOn(3.0f)) << "a sibling before it took the same name";

        ASSERT_TRUE(scene.MoveNode(*third, &holder, 0));
        Step();
        EXPECT_TRUE(isOn(5.0f)) << "reordered";

        ASSERT_TRUE(scene.CopyNode(*first, holder, 0, "Player"_intern));
        Step();
        EXPECT_TRUE(isOn(1.0f)) << "a sibling of the same name inserted";

        holder.RemoveChild(holder.GetChildren().front().Get());
        Step();
        EXPECT_TRUE(isOn(5.0f)) << "removed";

        scene.GetRootNode().RemoveChild(&holder);
        const Vec3 left = PlaceOf("Cup");
        Step();
        EXPECT_EQ(PlaceOf("Cup"), left) << "nothing to follow";
    }

    TEST_F(BoneAttachmentTest, FollowsWhatTheFieldsAndTheModelNowName) {
        GlbBuilder builder;
        const Vector<uint8_t> other = builder.Build(R"("nodes":[{"name":"rig","children":[1]},{"name":"hand","translation":[0,2,0]}])");
        WriteModel("other.glb", String(reinterpret_cast<const char*>(other.data()), other.size()));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", Model("Player", {}, ""), Model("Spare", R"(x="3")", ""), Follower("Cup", "Player", "hand"))));
        Step();
        BoneAttachmentComponent& attachment = Component<BoneAttachmentComponent>("Cup");

        attachment._node = "Spare";
        Step();
        EXPECT_LT(Distance(PlaceOf("Cup"), JointPlace("Spare", "hand")), kPlaceTolerance);

        attachment._joint = "arm"_intern;
        Step();
        EXPECT_LT(Distance(PlaceOf("Cup"), JointPlace("Spare", "arm")), kPlaceTolerance);

        attachment._joint = "hand"_intern;
        Step();
        ModelRendererComponent& renderer = Component<ModelRendererComponent>("Spare");
        renderer._model = PoolString::Intern(ModelFile("other.glb"));
        renderer.OnPropertyWritten("model");
        Step();
        EXPECT_LT(Distance(PlaceOf("Cup"), {3.0f, 2.0f, 0.0f}), kPlaceTolerance) << "another model";

        // A reload of the file is a new resource with the joint at another place
        const Vector<uint8_t> moved = GlbBuilder{}.Build(R"("nodes":[{"name":"hand","translation":[0,4,0]}])");
        WriteModel("other.glb", String(reinterpret_cast<const char*>(moved.data()), moved.size()));
        CoreManager::GetResourceManager().ClearCache();
        ModelEvents::ModelReloadedEvent::Emit(PoolString::Intern(ModelFile("other.glb")));
        Step();
        EXPECT_LT(Distance(PlaceOf("Cup"), {3.0f, 4.0f, 0.0f}), kPlaceTolerance) << "reloaded";
    }

    TEST_F(BoneAttachmentTest, ASteadyFrameAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", Model("Player"), Follower("Cup", "Player", "hand"))));
        Step(3);

        ExpectNoAllocations([] { SceneEvents::SceneUpdateEvent::Emit(static_cast<float>(kStep)); });
    }

}  // namespace BECore::Tests
