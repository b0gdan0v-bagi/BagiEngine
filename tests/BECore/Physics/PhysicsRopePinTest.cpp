// The pins of a rope that name a joint of a model, and a rope handed from one pin to another at runtime.

#include <BECore/Physics/PhysicsRopeTestSupport.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>

namespace BECore::Tests {

    namespace {

        constexpr float kPlaceTolerance = 1.0e-3f;

        /// A node `hand` at (@p x, 0, 0) that the clip `wave` carries 2 units along X in 4 s, and a node `wrist` turned a quarter about Z
        Vector<uint8_t> HandsGlb(float x) {
            GlbBuilder builder;
            const uint32_t times = builder.Accessor<float>("SCALAR", {0.0f, 4.0f});
            const uint32_t places = builder.Accessor<float>("VEC3", {x, 0.0f, 0.0f, x + 2.0f, 0.0f, 0.0f});
            return builder.Build(Format(R"("nodes":[{{"name":"hand","translation":[{},0,0]}},{{"name":"wrist","rotation":[0,0,0.70710678,0.70710678]}}],)"
                                        R"("animations":[{{"name":"wave","samplers":[{{"input":{},"output":{}}}],"channels":[{{"sampler":0,"target":{{"node":0,"path":"translation"}}}}]}}])",
                                        x, times, places));
        }

        /// A node `Hero` at (1, 1, 0), twice the size, that shows the model of HandsGlb(), with @p components besides
        String Hero(StringView components = {}) {
            return Format(R"(<node name="Hero"><components><component type="TransformComponent" x="1" y="1" scaleX="2" scaleY="2" scaleZ="2"/>
                <component type="ModelRendererComponent" model="physics_models/hands.glb"/>{}</components></node>)",
                          components);
        }

        /// A rope of 1 m hanging from the end @p end, given as the attributes and elements of its pin
        String HungRope(StringView attributes, StringView offset = {}, StringView more = {}) {
            return Format(R"(<node name="Rope"><components><component type="RopeComponent" length="1" {}><start {}>{}</start></component></components></node>)", more, attributes, offset);
        }

        class PhysicsRopePinTest : public PhysicsModelScene3DTest {
        protected:
            void SetUp() override {
                PhysicsModelScene3DTest::SetUp();
                WriteHands(0.5f);
            }

            void WriteHands(float x) const {
                const Vector<uint8_t> file = HandsGlb(x);
                WriteModel("hands.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));
            }

            RopeComponent& TheRope() const {
                return Component<RopeComponent>("Rope");
            }

            Vec3 First() const {
                return TheRope().GetParticles().front();
            }

            static RopePin PinTo(StringView node, PoolString joint = {}) {
                RopePin pin;
                pin.node = String(node);
                pin.joint = joint;
                return pin;
            }

            static void ExpectAt(const Vec3& particle, const Vec3& place) {
                EXPECT_LT(Distance(particle, place), kPlaceTolerance) << "(" << particle.x << ", " << particle.y << ", " << particle.z << ")";
            }
        };

    }  // namespace

    TEST_F(PhysicsRopePinTest, AnEndFollowsAJointThroughTheNodeAndItsAnimation) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Hero(R"(<component type="AnimatorComponent" clip="wave"/>)"), HungRope(R"(node="Hero" joint="hand")", R"(<offset y="0.25"/>)"))));
        Step();
        // The pose of the frame before: the first step reads the model at rest
        ExpectAt(First(), {2, 1.5f, 0});

        Step(2 * kStepsPerSecond);
        // 2 units in 4 s, in a node of twice the size, one step behind the animator
        const float moved = 2.0f * 2.0f * static_cast<float>(2 * kStepsPerSecond) / static_cast<float>(4 * kStepsPerSecond);
        EXPECT_NEAR(First().x, 2.0f + moved, 0.05f);
        EXPECT_NEAR(First().y, 1.5f, kPlaceTolerance);
    }

    TEST_F(PhysicsRopePinTest, AClampedEndLeavesAlongTheTurnOfItsJoint) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Hero(), HungRope(R"(node="Hero" joint="wrist" clamp="true")"))));
        Step(kStepsPerSecond);

        ExpectAt(First(), {1, 1, 0});
        ExpectAt(TheRope().GetParticles()[1], {1.0f + 1.0f / 16.0f, 1, 0});
    }

    TEST_F(PhysicsRopePinTest, ASwitchedEndGoesToItsNewPinInTheTimeAsked) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, Peg("Left", 0, 2), Peg("Right", 0.5f, 2), HungRope(R"(node="Left")", {}, R"(switchSeconds="0.5")"))));
        Step(kStepsPerSecond);

        TheRope().SetPin(RopeEnd::Start, PinTo("Right"), 1.0f);
        Step(kStepsPerSecond / 2);
        ExpectAt(First(), {0.25f, 2, 0});
        Step(kStepsPerSecond / 2);
        ExpectAt(First(), {0.5f, 2, 0});

        // A write of the field takes the time of the component
        TheRope().SetStart(PinTo("Left"));
        Step(kStepsPerSecond / 4);
        ExpectAt(First(), {0.25f, 2, 0});
        Step(kStepsPerSecond / 4);
        ExpectAt(First(), {0, 2, 0});

        TheRope().SetPin(RopeEnd::Start, PinTo("Right"), 0.0f);
        Step();
        ExpectAt(First(), {0.5f, 2, 0});
    }

    TEST_F(PhysicsRopePinTest, AHandOverToAJointPassesEveryPlaceBetweenWithoutAJump) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, Peg("Hook", 0, 2), Hero(), HungRope(R"(node="Hook" clamp="true")"))));
        Step(kStepsPerSecond);

        RopePin hand = PinTo("Hero", "hand"_intern);
        hand.clamp = true;
        TheRope().SetPin(RopeEnd::Start, hand, 0.5f);
        Vec3 before = First();
        Vec3 secondBefore = TheRope().GetParticles()[1];
        for (int i = 0; i < kStepsPerSecond; ++i) {
            Step();
            // (2, 1, 0) is 2.24 away: 32 steps of the blend, and the neighbour of the clamp no farther
            EXPECT_LT(Distance(First(), before), 0.08f) << i;
            EXPECT_LT(Distance(TheRope().GetParticles()[1], secondBefore), 0.09f) << i;
            before = First();
            secondBefore = TheRope().GetParticles()[1];
        }
        ExpectAt(First(), {2, 1, 0});
    }

    TEST_F(PhysicsRopePinTest, AnEndWhoseTargetIsRemovedStaysAndIsLoggedOnce) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Hero(), HungRope(R"(node="Hero" joint="hand")"))));
        Step();
        LogRecorder log;

        Main().GetRootNode().RemoveChild(&Node("Hero"));
        Step(kStepsPerSecond);
        LogEvent::Flush();

        ExpectAt(First(), {2, 1, 0});
        EXPECT_EQ(log.Count(LogLevel::Error, {"'start.node' names no node"}), 1u);
    }

    TEST_F(PhysicsRopePinTest, AReloadedModelIsAskedForTheJointAgain) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Hero(), HungRope(R"(node="Hero" joint="hand")"))));
        Step();
        ExpectAt(First(), {2, 1, 0});

        WriteHands(0.75f);
        CoreManager::GetResourceManager().ClearCache();
        Component<ModelRendererComponent>("Hero").ReloadModel();
        Step();
        ExpectAt(First(), {2.5f, 1, 0});
    }

    TEST_F(PhysicsRopePinTest, AJointNoModelHasLaysNoRopeHoldsAHangingOneAndIsFound) {
        constexpr StringView kBare = R"(<node name="Bare"><components><component type="RopeComponent" length="1"><end node="Hero" joint="tail"/></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, Hero(), HungRope(R"(node="Hero" joint="hand")"), kBare)));
        LogRecorder log;
        Step();
        EXPECT_TRUE(Component<RopeComponent>("Bare").GetParticles().empty());

        TheRope().SetPin(RopeEnd::Start, PinTo("Hero", "tail"_intern), 0.25f);
        Step(kStepsPerSecond);
        LogEvent::Flush();

        ExpectAt(First(), {2, 1, 0});
        EXPECT_EQ(log.Count(LogLevel::Error, {"'Bare'", "'end.joint' names no joint"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"'Rope'", "'start.joint' names no joint"}), 1u);
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "Bare", "end", "names no joint"), 1u);
    }

}  // namespace BECore::Tests
