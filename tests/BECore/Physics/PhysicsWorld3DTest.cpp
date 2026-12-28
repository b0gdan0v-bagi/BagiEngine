// The 3D physics world of a scene: when its Jolt world lives, which world component runs it, and what a write of its fields does.

#include <BECore/Logger/LogEvent.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Common/LogRecorder.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/PhysicsSimulation.h>
#include <TaskSystem/TaskManager.h>

namespace BECore::Tests {

    namespace {

        constexpr float kOtherGravity = -3.0f;
        constexpr uint32_t kFewerBodies = 64;
        constexpr float kGravityTolerance = 1.0e-4f;

        class PhysicsWorld3DTest : public PhysicsScene3DTest {
        protected:
            void TearDown() override {
                PhysicsSimulation::GetInstance().SetPaused(false);
                PhysicsScene3DTest::TearDown();
            }

            float GravityY() const {
                return JoltSystem().GetGravity().GetY();
            }
        };

        constexpr StringView kSecondWorld3D = R"(<node name="Other"><components><component type="PhysicsWorld3DComponent"><gravity x="0" y="-3" z="0"/></component></components></node>)";

    }  // namespace

    TEST_F(PhysicsWorld3DTest, TheJoltWorldLivesFromTheFirstStepUntilItsComponentLeaves) {
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));
        EXPECT_FALSE(Physics3D().IsBuilt());
        EXPECT_EQ(Physics3D().GetStepCount(), 0u);

        Step();
        ASSERT_TRUE(Physics3D().IsBuilt());
        EXPECT_EQ(Physics3D().GetStepCount(), 1u);
        EXPECT_NEAR(GravityY(), -9.81f, kGravityTolerance);
        EXPECT_GT(Physics3D().GetThreadCount(), 0u);

        Node("World3D").RemoveComponent("PhysicsWorld3DComponent"_intern);
        EXPECT_FALSE(Physics3D().IsBuilt());
        Step();
        EXPECT_FALSE(Physics3D().IsBuilt());
        EXPECT_EQ(Physics3D().GetStepCount(), 1u);
    }

    TEST_F(PhysicsWorld3DTest, ASecondWorldComponentWaitsAndTakesOverWhenTheFirstLeaves) {
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));
        Step();
        ASSERT_TRUE(Physics3D().IsBuilt());

        LogRecorder log;
        SceneNode& other = Insert(kSecondWorld3D);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"PhysicsWorld3DComponent already"}), 1u);
        Step();
        EXPECT_NEAR(GravityY(), -9.81f, kGravityTolerance);
        EXPECT_EQ(Physics3D().GetStepCount(), 2u);

        Node("World3D").RemoveComponent("PhysicsWorld3DComponent"_intern);
        EXPECT_FALSE(Physics3D().IsBuilt());
        Step();
        ASSERT_TRUE(Physics3D().IsBuilt());
        EXPECT_NEAR(GravityY(), kOtherGravity, kGravityTolerance);

        Main().GetRootNode().RemoveChild(&other);
        EXPECT_FALSE(Physics3D().IsBuilt());
    }

    TEST_F(PhysicsWorld3DTest, ADisabledWorldComponentAndTheGlobalPauseStepNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));
        Step();
        ASSERT_EQ(Physics3D().GetStepCount(), 1u);

        PhysicsSimulation::GetInstance().SetPaused(true);
        Step(4);
        EXPECT_EQ(Physics3D().GetStepCount(), 1u);
        PhysicsSimulation::GetInstance().SetPaused(false);
        Step();
        EXPECT_EQ(Physics3D().GetStepCount(), 2u);

        Component<PhysicsWorld3DComponent>("World3D").SetEnabled(false);
        Step(4);
        EXPECT_EQ(Physics3D().GetStepCount(), 2u);
        Component<PhysicsWorld3DComponent>("World3D").SetEnabled(true);
        Step();
        EXPECT_EQ(Physics3D().GetStepCount(), 3u);
    }

    TEST_F(PhysicsWorld3DTest, ASceneWithA2DWorldComponentIsSimulatedIn2DWhateverTheOrderOfTheNodes) {
        for (const bool first3D : {true, false}) {
            LogRecorder log;
            ASSERT_NO_FATAL_FAILURE(Load(first3D ? Format("{}{}", kWorld3D, kWorld) : Format("{}{}", kWorld, kWorld3D)));

            Step(3);

            EXPECT_TRUE(Physics().IsBuilt()) << first3D;
            EXPECT_FALSE(Physics3D().IsBuilt()) << first3D;
            EXPECT_EQ(Physics3D().GetStepCount(), 0u) << first3D;
            EXPECT_EQ(Physics().GetStepCount(), 3u) << first3D;
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Error, {"simulated in 2D", "does nothing"}), 1u) << first3D;
        }
    }

    TEST_F(PhysicsWorld3DTest, TheThreeDWorldTakesOverWhenTheTwoDOneLeaves) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, kWorld3D)));
        Step();
        ASSERT_FALSE(Physics3D().IsBuilt());

        Node("World").RemoveComponent("PhysicsWorld2DComponent"_intern);
        Step();
        EXPECT_TRUE(Physics3D().IsBuilt());
    }

    TEST_F(PhysicsWorld3DTest, AWriteOfGravityAppliesAtOnceAndOneOfMaxBodiesBuildsTheWorldAnew) {
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));
        Step();
        PhysicsWorld3DComponent& world = Component<PhysicsWorld3DComponent>("World3D");

        world.SetGravity({1.0f, kOtherGravity, 0.0f});
        ASSERT_TRUE(Physics3D().IsBuilt());
        EXPECT_NEAR(GravityY(), kOtherGravity, kGravityTolerance);
        EXPECT_NEAR(JoltSystem().GetGravity().GetX(), 1.0f, kGravityTolerance);

        world.SetMaxBodies(kFewerBodies);
        EXPECT_FALSE(Physics3D().IsBuilt());
        Step();
        ASSERT_TRUE(Physics3D().IsBuilt());
        EXPECT_EQ(JoltSystem().GetMaxBodies(), kFewerBodies);
        // Built anew from the components, which kept the gravity
        EXPECT_NEAR(GravityY(), kOtherGravity, kGravityTolerance);

        world.SetCollisionSteps(2);
        EXPECT_FALSE(Physics3D().IsBuilt());
        Step();
        EXPECT_TRUE(Physics3D().IsBuilt());
        world.SetUnitsPerMeter(0.5f);
        EXPECT_FALSE(Physics3D().IsBuilt());
    }

    TEST_F(PhysicsWorld3DTest, AChangedGravityWakesASleepingBodyAndAnotherWriteDoesNot) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 0.5f))));
        Step(5 * kStepsPerSecond);
        RigidBodyComponent& body = Component<RigidBodyComponent>("Ball");
        ASSERT_FALSE(body.IsAwake());
        PhysicsWorld3DComponent& world = Component<PhysicsWorld3DComponent>("World3D");
        const float rest = Require(Node("Ball").FindTransform()).GetPosition().y;

        world.SetGravity(world.GetGravity());
        EXPECT_FALSE(body.IsAwake());

        world.SetGravity({0.0f, -kOtherGravity, 0.0f});
        Step(kStepsPerSecond);

        EXPECT_GT(Require(Node("Ball").FindTransform()).GetPosition().y, rest + 1.0f);
    }

    TEST_F(PhysicsWorld3DTest, ValuesOutOfRangeAreClampedWithOneErrorAndOneFinding) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" collisionSteps="500" maxBodies="0" unitsPerMeter="-1">
            <gravity x="0" y="-1e30" z="0"/></component></components></node>)"));

        const ContentFindings findings = Validate();
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "World3D", "collisionSteps", "taken as 64"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "World3D", "maxBodies", "taken as 1"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "World3D", "unitsPerMeter", "taken as 1"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "World3D", "gravity", "outside what the physics world takes"), 1u);

        LogRecorder log;
        Step();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"'collisionSteps' is 500"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"'maxBodies' is 0"}), 1u);
        ASSERT_TRUE(Physics3D().IsBuilt());
        EXPECT_EQ(JoltSystem().GetMaxBodies(), 1u);
        EXPECT_NEAR(GravityY(), -1.0e5f, 1.0f);
    }

    TEST_F(PhysicsWorld3DTest, AWorldComponentThatDoesNothingIsAFindingAndANotANumberGravityTakesTheDefault) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, kWorld)));
        const ContentFindings both = Validate();
        EXPECT_EQ(CountFindings(both, ContentSeverity::Error, "World3D", "", "simulated in 2D or in 3D"), 1u);

        Node("World").RemoveComponent("PhysicsWorld2DComponent"_intern);
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "World3D", "", "simulated in 2D or in 3D"), 0u);
        Insert(kSecondWorld3D);
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "Other", "", "PhysicsWorld3DComponent already"), 1u);
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "World3D", "", "does nothing"), 0u);

        Component<PhysicsWorld3DComponent>("World3D").SetGravity({0.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f});
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "World3D", "gravity", "taken as -9.81"), 1u);
    }

    TEST_F(PhysicsWorld3DTest, AWriteOfTheHitSpeedThresholdReachesTheLiveWorldWithoutDroppingIt) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" unitsPerMeter="2" hitSpeedThreshold="10"/></components></node>)"));
        Step();
        ASSERT_TRUE(Physics3D().IsBuilt());
        // The world takes metres per second
        EXPECT_NEAR(Physics3D().GetState().built.hitSpeedThreshold, 5.0f, kGravityTolerance);
        const JPH::PhysicsSystem* const system = &JoltSystem();

        Component<PhysicsWorld3DComponent>("World3D").SetHitSpeedThreshold(40.0f);

        ASSERT_TRUE(Physics3D().IsBuilt());
        EXPECT_EQ(&JoltSystem(), system);
        EXPECT_NEAR(Physics3D().GetState().built.hitSpeedThreshold, 20.0f, kGravityTolerance);
    }

    TEST_F(PhysicsWorld3DTest, AHitSpeedThresholdBelowZeroOrNotANumberIsAFindingAndTheDefaultIsTaken) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" hitSpeedThreshold="-4"/></components></node>)"));
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "World3D", "hitSpeedThreshold", "taken as 0"), 1u);

        PhysicsWorld3DComponent& world = Component<PhysicsWorld3DComponent>("World3D");
        world.SetHitSpeedThreshold(std::numeric_limits<float>::quiet_NaN());
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "World3D", "hitSpeedThreshold", "taken as 1"), 1u);

        Step();
        ASSERT_TRUE(Physics3D().IsBuilt());
        EXPECT_EQ(Physics3D().GetState().built.hitSpeedThreshold, 1.0f);
    }

    TEST_F(PhysicsWorld3DTest, TheThreadCountReadBackIsThatOfTheBuiltWorld) {
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));
        Physics3D().SetThreadCount(1);
        EXPECT_EQ(Physics3D().GetThreadCount(), 0u);

        Step();

        EXPECT_EQ(Physics3D().GetThreadCount(), 1u);
    }

    TEST_F(PhysicsWorld3DTest, TheFieldsOfTheWorldComponentReadBackFromAFile) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" unitsPerMeter="2" collisionSteps="3" maxBodies="500">
            <gravity x="0" y="-20" z="5"/></component></components></node>)"));
        const PhysicsWorld3DComponent& world = Component<PhysicsWorld3DComponent>("World3D");

        EXPECT_EQ(world.GetUnitsPerMeter(), 2.0f);
        EXPECT_EQ(world.GetCollisionSteps(), 3);
        EXPECT_EQ(world.GetMaxBodies(), 500u);
        EXPECT_EQ(world.GetGravity().y, -20.0f);
        EXPECT_EQ(world.GetGravity().z, 5.0f);
    }

    namespace {

        template <typename Records>
        size_t CountLive(const Records& records) {
            size_t live = 0;
            for (const auto& record : records.GetAll()) {
                live += record.component != nullptr ? 1 : 0;
            }
            return live;
        }

        constexpr StringView kBodyWithChildCollider = R"(<node name="Body"><components><component type="TransformComponent" y="5"/><component type="RigidBodyComponent"/></components>
            <children><node name="Part"><components><component type="TransformComponent"/><component type="SphereColliderComponent" radius="1"/></components></node></children></node>)";

    }  // namespace

    TEST_F(PhysicsWorld3DTest, BodiesAndCollidersRegisterOnceWhetherTheyComeBeforeOrAfterTheWorldComponentAndLeaveCleanly) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", BallNode("Early", 0.0f, 0.0f), kWorld3D)));
        Step();
        SceneNode& late = Insert(BallNode("Late", 1.0f, 1.0f));
        Step();

        const PhysicsWorld3DState& state = Physics3D().GetState();
        EXPECT_EQ(CountLive(state.bodies), 2u);
        EXPECT_EQ(CountLive(state.colliders), 2u);
        EXPECT_EQ(state.bodies.GetAll().size(), 2u);
        // The same two bodies are registered with the 2D system, which has no world component and steps nothing
        EXPECT_EQ(CountLive(Physics().GetState().bodies), 2u);

        Main().GetRootNode().RemoveChild(&late);
        EXPECT_EQ(CountLive(state.bodies), 1u);
        EXPECT_EQ(CountLive(state.colliders), 1u);
        EXPECT_EQ(CountLive(Physics().GetState().bodies), 1u);
        Step();
        EXPECT_EQ(state.bodies.GetAll().size(), 1u);
        EXPECT_EQ(state.colliders.GetAll().size(), 1u);

        Node("Early").RemoveComponent("RigidBodyComponent"_intern);
        EXPECT_EQ(CountLive(state.bodies), 0u);
        EXPECT_EQ(CountLive(state.colliders), 1u);
    }

    TEST_F(PhysicsWorld3DTest, AColliderOnAChildResolvesItsOwnerBodyAndOneWithoutABodyHasNone) {
        ASSERT_NO_FATAL_FAILURE(Load(
            Format("{}{}<node name=\"Loose\"><components><component type=\"TransformComponent\"/><component type=\"BoxColliderComponent\"/></components></node>", kWorld3D, kBodyWithChildCollider)));
        Step();

        const PhysicsWorld3DState& state = Physics3D().GetState();
        RigidBodyComponent* const body = &Component<RigidBodyComponent>("Body");
        ColliderComponent* const part = &Component<SphereColliderComponent>("Part");
        ColliderComponent* const loose = &Component<BoxColliderComponent>("Loose");
        size_t checked = 0;
        for (const PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            if (record.component == part) {
                EXPECT_EQ(record.owner, body);
                ++checked;
            } else if (record.component == loose) {
                EXPECT_EQ(record.owner, nullptr);
                ++checked;
            }
        }
        EXPECT_EQ(checked, 2u);
    }

    TEST_F(PhysicsWorld3DTest, APhysicsComponentInASceneWithNo3DWorldComponentMakesNoJoltObject) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, BallNode("Ball", 0.0f, 0.0f))));
        Step(3);

        EXPECT_TRUE(Physics().IsBuilt());
        EXPECT_FALSE(Physics3D().IsBuilt());
        EXPECT_EQ(Physics3D().GetStepCount(), 0u);
    }

}  // namespace BECore::Tests
