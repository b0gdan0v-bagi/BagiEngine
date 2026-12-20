// A rope with `joints`: the joints of the model on its node take the rope, whatever hierarchy they have and whatever else poses the model.

#include <BECore/Physics/PhysicsRopeTestSupport.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Events/SceneEvents.h>
#include <cmath>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kPlaceTolerance = 1.0e-3f;
        constexpr int kJoints = 5;

        /// Joints `j0` to `j4` along X, @p spacing apart, all below the node `rig` or each below the one before it, and a node `other` that is no
        /// joint of the rope, which the clip `wave` carries along Z
        Vector<uint8_t> ChainGlb(bool chained, float spacing) {
            GlbBuilder builder;
            const uint32_t times = builder.Accessor<float>("SCALAR", {0.0f, 4.0f});
            const uint32_t places = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f});
            String nodes = chained ? R"({"name":"rig","children":[1,6]})" : R"({"name":"rig","children":[1,2,3,4,5,6]})";
            for (int i = 0; i < kJoints; ++i) {
                const String child = chained && i + 1 < kJoints ? Format(R"(,"children":[{}])", i + 2) : String{};
                const float x = chained && i > 0 ? spacing : spacing * static_cast<float>(i);
                AppendFormat(nodes, R"(,{{"name":"j{}","translation":[{},0,0]{}}})", i, x, child);
            }
            nodes += R"(,{"name":"other"})";
            return builder.Build(
                Format(R"("nodes":[{}],"animations":[{{"name":"wave","samplers":[{{"input":{},"output":{}}}],"channels":[{{"sampler":0,"target":{{"node":6,"path":"translation"}}}}]}}])", nodes, times,
                       places));
        }

        constexpr StringView kJointNames = R"(<joints><item value="j0"/><item value="j1"/><item value="j2"/><item value="j3"/><item value="j4"/></joints>)";

        /// A node `Rope` at (0, 2, 0) that shows @p model and hangs it: @p pins are the elements of the rope beside its joints
        String SkinnedRope(StringView model, StringView pins, StringView components = {}, StringView attributes = {}, StringView joints = kJointNames) {
            return Format(R"(<node name="Rope"><components><component type="TransformComponent" y="2" {}/>
                <component type="ModelRendererComponent" model="physics_models/{}" exactBounds="true"/>
                <component type="RopeComponent">{}{}</component>{}</components></node>)",
                          attributes, model, pins, joints, components);
        }

        class PhysicsRopeSkinTest : public PhysicsModelScene3DTest {
        protected:
            void SetUp() override {
                PhysicsModelScene3DTest::SetUp();
                Write("flat.glb", ChainGlb(false, 0.25f));
                Write("chained.glb", ChainGlb(true, 0.25f));
            }

            void Write(const char* name, const Vector<uint8_t>& file) const {
                WriteModel(name, String(reinterpret_cast<const char*>(file.data()), file.size()));
            }

            /// The matrix of the node @p joint of the model on @p node, from its space to that of the scene
            Mat4 JointMatrix(StringView node, StringView joint) const {
                const ModelRendererComponent& renderer = Component<ModelRendererComponent>(node);
                const uint32_t index = Require(FindNode(Require(renderer.GetModel()).GetData(), PoolString::Intern(joint)));
                return Require(Node(node).FindTransform()).GetWorldMatrix() * renderer.GetNodeMatrices()[index];
            }

            Vec3 JointPlace(StringView joint, StringView node = "Rope") const {
                return JointMatrix(node, joint).Column(3).XYZ();
            }

            /// Every joint stands on its particle, its X along the segment it starts (the last: that reaches it), as the chain lies at rest
            void ExpectJointsOnTheRope(float length) const {
                const Span<const Vec3> particles = Component<RopeComponent>("Rope").GetParticles();
                ASSERT_EQ(particles.size(), static_cast<size_t>(kJoints));
                for (int i = 0; i < kJoints; ++i) {
                    const Mat4 joint = JointMatrix("Rope", Format("j{}", i));
                    EXPECT_LT(Distance(joint.Column(3).XYZ(), particles[i]), kPlaceTolerance) << i;
                    const size_t from = static_cast<size_t>(eastl::min(i, kJoints - 2));
                    const Vec3 segment = particles[from + 1] - particles[from];
                    EXPECT_NEAR(Distance(particles[from + 1], particles[from]), length / (kJoints - 1), 0.01f) << i;
                    const Vec3 along = joint.TransformDirection({1, 0, 0}).Normalized();
                    EXPECT_LT(Distance(along, segment.Normalized()), 0.01f) << i;
                    // The rope lies in the XY plane, so a joint that is not twisted keeps its Z
                    EXPECT_LT(Distance(joint.TransformDirection({0, 0, 1}).Normalized(), {0, 0, 1}), 0.01f) << i;
                }
            }
        };

    }  // namespace

    TEST_F(PhysicsRopeSkinTest, TheJointsOfAFlatAndOfAChainedModelTakeTheRope) {
        for (const StringView model : {StringView("flat.glb"), StringView("chained.glb")}) {
            SCOPED_TRACE(String(model).c_str());
            ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Peg("Hook", 0, 2), SkinnedRope(model, R"(<start node="Hook"/>)"))));
            Step(kStepsPerSecond / 2);

            ASSERT_NO_FATAL_FAILURE(ExpectJointsOnTheRope(1.0f));
            EXPECT_LT(JointPlace("j4").y, 1.6f) << "it swings down from the hook";
        }
    }

    TEST_F(PhysicsRopeSkinTest, TheSegmentsAreThoseOfTheRestPoseAsTheNodeScalesIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Peg("Hook", 0, 2), SkinnedRope("chained.glb", R"(<start node="Hook"/>)", {}, R"(scaleX="2" scaleY="2" scaleZ="2")"))));
        Step(kStepsPerSecond / 2);

        ASSERT_NO_FATAL_FAILURE(ExpectJointsOnTheRope(2.0f));
    }

    TEST_F(PhysicsRopeSkinTest, AClampedEndTurnsItsJointAsThePinAndLeavesItAsTheChainDoesAtRest) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Peg("Hook", 0, 2), SkinnedRope("flat.glb", R"(<start node="Hook" clamp="true"/>)"))));
        Step(kStepsPerSecond);

        EXPECT_LT(Distance(JointPlace("j1"), {0.25f, 2, 0}), kPlaceTolerance);
        EXPECT_LT(Distance(JointMatrix("Rope", "j0").TransformDirection({1, 0, 0}), {1, 0, 0}), kPlaceTolerance);
    }

    TEST_F(PhysicsRopeSkinTest, TheTwistOfAClampedEndIsSharedAlongTheChain) {
        // A quarter turn about the line of the rope, which hangs straight between the two
        constexpr StringView kTurned = R"(<node name="Turned"><components><component type="TransformComponent" x="1" y="2">
            <rotation x="0.707107" y="0" z="0" w="0.707107"/></component></components></node>)";
        const String rope = SkinnedRope("flat.glb", R"(<start node="Hook" clamp="true"/><end node="Turned" clamp="true"/>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, Peg("Hook", 0, 2), kTurned, rope)));
        Step(kStepsPerSecond);

        for (int i = 0; i < kJoints; ++i) {
            const float angle = 0.5f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(kJoints - 1);
            const Vec3 side = JointMatrix("Rope", Format("j{}", i)).TransformDirection({0, 0, 1}).Normalized();
            EXPECT_LT(Distance(side, {0, -std::sin(angle), std::cos(angle)}), 0.05f) << i;
        }
    }

    TEST_F(PhysicsRopeSkinTest, AnEndStaysOnAMovingJointWhileTheAnimatorOfTheModelPlaysOn) {
        constexpr StringView kHand = R"(<node name="Hand"><components><component type="TransformComponent" x="0.5" y="2"/>
            <component type="ModelRendererComponent" model="physics_models/flat.glb"/><component type="AnimatorComponent" clip="wave"/></components></node>)";
        const String rope = SkinnedRope("chained.glb", R"(<start node="Rope"/><end node="Hand" joint="other"/>)", R"(<component type="AnimatorComponent" clip="wave"/>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, kHand, rope)));

        for (int i = 0; i < kStepsPerSecond; ++i) {
            Step();
            ASSERT_LT(Distance(JointPlace("j4"), JointPlace("other", "Hand")), 1.0e-3f) << i;
        }
        EXPECT_NEAR(JointPlace("other", "Hand").z, 0.25f, 0.02f);
        EXPECT_NEAR(JointPlace("other").z, 0.25f, 0.02f) << "a node the rope does not name keeps what the animator gave it";
        EXPECT_LT(Distance(JointPlace("j0"), {0, 2, 0}), kPlaceTolerance);
    }

    TEST_F(PhysicsRopeSkinTest, ASteadyFrameOfASkinnedRopeAllocatesNothing) {
        const String rope = SkinnedRope("chained.glb", R"(<start node="Rope" clamp="true"/><end node="Hand" joint="other"/>)");
        constexpr StringView kHand = R"(<node name="Hand"><components><component type="TransformComponent" x="0.5" y="2"/>
            <component type="ModelRendererComponent" model="physics_models/flat.glb"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, kHand, rope)));
        Step(3);

        // The global event alone: what the world does after the animators of a frame
        ExpectNoAllocations([] { SceneEvents::SceneUpdateEvent::Emit(static_cast<float>(kStep)); });
    }

    TEST_F(PhysicsRopeSkinTest, AReloadedModelLaysTheRopeAsItsNewRestPose) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Peg("Hook", 0, 2), SkinnedRope("flat.glb", R"(<start node="Hook"/>)"))));
        Step();

        Write("flat.glb", ChainGlb(false, 0.5f));
        CoreManager::GetResourceManager().ClearCache();
        Component<ModelRendererComponent>("Rope").ReloadModel();
        Step(kStepsPerSecond / 2);

        ASSERT_NO_FATAL_FAILURE(ExpectJointsOnTheRope(2.0f));
    }

    TEST_F(PhysicsRopeSkinTest, AJointTheModelHasNotLaysNoRopeLeavesThePoseAndIsFound) {
        constexpr StringView kBad = R"(<joints><item value="j0"/><item value="tail"/></joints>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Peg("Hook", 0, 2), SkinnedRope("flat.glb", R"(<start node="Hook"/>)", {}, {}, kBad))));
        LogRecorder log;
        Step(3);
        LogEvent::Flush();

        EXPECT_TRUE(Component<RopeComponent>("Rope").GetParticles().empty());
        EXPECT_LT(Distance(JointPlace("j4"), {1, 2, 0}), kPlaceTolerance);
        EXPECT_EQ(log.Count(LogLevel::Error, {"'joints' names no chain"}), 1u);
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "Rope", "joints", "names no chain"), 1u);
    }

}  // namespace BECore::Tests
