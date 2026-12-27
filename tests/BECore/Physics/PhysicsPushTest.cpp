// The forces, impulses and torques of RigidBodyComponent: what a step of each world makes of them, what drops one and what no solver is given

#include <BECore/Logger/LogEvent.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Common/LogRecorder.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/PhysicsSimulation.h>
#include <cmath>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kNear = 1.0e-3f;
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kHuge = std::numeric_limits<float>::max();

        constexpr StringView kStillWorld = R"(<node name="World"><components><component type="PhysicsWorld2DComponent"><gravity x="0" y="0"/></component></components></node>)";
        /// Two scene units to a metre, so that a length taken as metres shows
        constexpr StringView kScaledWorld3D =
            R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" unitsPerMeter="2"><gravity x="0" y="0" z="0"/></component></components></node>)";

        String Ball3D(StringView name, float x, StringView body = {}) {
            return ContactBall3D(name, x, 0.0f, {}, body);
        }

        bool IsFinite(const Vec3& value) {
            return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
        }

        class PhysicsPushTest : public PhysicsSceneTest {
        protected:
            void TearDown() override {
                PhysicsSimulation::GetInstance().SetPaused(false);
                PhysicsSceneTest::TearDown();
            }

            RigidBodyComponent& Body(StringView node) const {
                return Component<RigidBodyComponent>(node);
            }

            b2BodyId BoxBody(StringView node) const {
                return Physics().GetState().bodies.Get(Body(node)).body;
            }

            /// In kilograms, of a built body
            float Mass(StringView node) const {
                return b2Body_GetMass(BoxBody(node));
            }
        };

        class PhysicsPush3DTest : public PhysicsScene3DTest {
        protected:
            void TearDown() override {
                PhysicsSimulation::GetInstance().SetPaused(false);
                PhysicsScene3DTest::TearDown();
            }

            RigidBodyComponent& Body(StringView node) const {
                return Component<RigidBodyComponent>(node);
            }

            const JPH::Body& JoltBody(StringView node) const {
                const JPH::BodyID id = Physics3D().GetState().bodies.Get(Body(node)).body;
                return *JoltSystem().GetBodyLockInterfaceNoLock().TryGetBody(id);
            }

            float Mass(StringView node) const {
                return 1.0f / JoltBody(node).GetMotionProperties()->GetInverseMass();
            }
        };

    }  // namespace

    TEST_F(PhysicsPushTest, AnImpulseChangesTheVelocityByItOverTheMassAndAForceActsForOneStep) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld, BallNode("Ball", 0.0f, 0.0f))));
        Step();
        const float mass = Mass("Ball");
        ASSERT_GT(mass, 0.0f);

        // Scene units: an impulse of mass times a speed gives that speed, z is not read
        Body("Ball").AddImpulse({mass * 30.0f, mass * -20.0f, 5.0f});
        Step();
        Vec3 velocity = Body("Ball").GetLinearVelocity();
        EXPECT_NEAR(velocity.x, 30.0f, kNear);
        EXPECT_NEAR(velocity.y, -20.0f, kNear);

        // Two calls in one step add up, and nothing of them is left for the next
        const float force = mass * 16.0f * kStepsPerSecond;
        for (int i = 0; i < 4; ++i) {
            Body("Ball").AddForce({force, 0.0f, 0.0f});
            Body("Ball").AddForce({force, 0.0f, 0.0f});
            Step();
        }
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().x, 30.0f + 4 * 32.0f, 0.01f);
        Step(4);
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().x, 30.0f + 4 * 32.0f, 0.01f);
        EXPECT_EQ(Body("Ball").GetSettings().linearVelocity, Vec3{});
    }

    TEST_F(PhysicsPushTest, ATorqueTurnsABodyByItOverTheInertia) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld, BallNode("Ball", 0.0f, 0.0f))));
        Step();
        // In kg m^2, which a torque in scene units reaches through the square of the units per metre
        const float inertia = b2Body_GetRotationalInertia(BoxBody("Ball"));
        const float units = Physics().GetState().unitsPerMeter;

        Body("Ball").AddTorque({7.0f, 7.0f, inertia * units * units * 2.0f * kStepsPerSecond});
        Step();

        EXPECT_NEAR(Body("Ball").GetAngularVelocity().z, 2.0f, kNear);
    }

    TEST_F(PhysicsPushTest, APushWakesASleepingBodyAndOneOfNothingDoesNot) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor, BallNode("Ball", 380.0f, 350.0f))));
        Step(kSettleSteps);
        ASSERT_FALSE(Body("Ball").IsAwake());

        Body("Ball").AddForce({});
        Body("Ball").AddImpulse({});
        Step();
        EXPECT_FALSE(Body("Ball").IsAwake());

        Body("Ball").AddImpulse({0.0f, Mass("Ball") * -300.0f, 0.0f});
        Step();
        EXPECT_TRUE(Body("Ball").IsAwake());
        EXPECT_LT(Body("Ball").GetLinearVelocity().y, -200.0f);

        Step(kSettleSteps);
        ASSERT_FALSE(Body("Ball").IsAwake());
        Body("Ball").AddForce({0.0f, Mass("Ball") * -5000.0f, 0.0f});
        Step();
        EXPECT_TRUE(Body("Ball").IsAwake());
    }

    TEST_F(PhysicsPushTest, APushWaitsForTheBodyToBeMade) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld, BallNode("Ball", 0.0f, 0.0f))));
        // A ball of radius 20 units, 0.2 m, at a density of 1: about 0.1257 kg
        const float impulse = 0.1257f * 100.0f;
        Body("Ball").AddImpulse({impulse, 0.0f, 0.0f});
        Step();
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().x, 100.0f, 0.5f);

        SceneNode& late = Insert(BallNode("Late", 300.0f, 0.0f));
        Require(late.GetComponent<RigidBodyComponent>()).AddImpulse({impulse, 0.0f, 0.0f});
        Step();
        EXPECT_NEAR(Body("Late").GetLinearVelocity().x, 100.0f, 0.5f);
    }

    TEST_F(PhysicsPushTest, ABodyThatIsNotDynamicOrIsSwitchedOffDropsAPush) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kStillWorld, BallNode("Static", 0.0f, 0.0f, R"(bodyType="Static")"), BallNode("Kinematic", 200.0f, 0.0f, R"(bodyType="Kinematic")"),
                                            BallNode("Off", 400.0f, 0.0f, R"(enabled="false")"))));
        Step();
        for (const StringView node : {"Static", "Kinematic", "Off"}) {
            Body(node).AddImpulse({100.0f, 0.0f, 0.0f});
            Body(node).AddForce({100.0f, 0.0f, 0.0f});
            Body(node).AddTorque({0.0f, 0.0f, 100.0f});
        }
        Step();
        for (const StringView node : {"Static", "Kinematic", "Off"}) {
            EXPECT_EQ(Body(node).GetLinearVelocity(), Vec3{}) << String(node).c_str();
            EXPECT_EQ(Body(node).GetAngularVelocity(), Vec3{}) << String(node).c_str();
        }
        // Dropped by the step, not kept for when the body can take it
        Body("Off").SetEnabled(true);
        Step();
        EXPECT_EQ(Body("Off").GetLinearVelocity(), Vec3{});
    }

    TEST_F(PhysicsPushTest, ARemovedBodyIgnoresAPush) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld, BallNode("Ball", 0.0f, 0.0f))));
        const IntrusivePtr<SceneNode> ball(&Node("Ball"));
        RigidBodyComponent& body = Body("Ball");
        Step();
        body.AddImpulse({10.0f, 0.0f, 0.0f});
        Main().GetRootNode().RemoveChild(ball.Get());
        EXPECT_FALSE(body.TakePushes());

        body.AddImpulse({10.0f, 0.0f, 0.0f});
        EXPECT_FALSE(body.TakePushes());
    }

    TEST_F(PhysicsPushTest, APausedWorldDropsForcesAndKeepsImpulses) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld, BallNode("Ball", 0.0f, 0.0f))));
        Step();
        const float mass = Mass("Ball");

        PhysicsSimulation::GetInstance().SetPaused(true);
        Body("Ball").AddImpulse({mass * 10.0f, 0.0f, 0.0f});
        Body("Ball").AddForce({0.0f, mass * 1.0e4f, 0.0f});
        Body("Ball").AddTorque({0.0f, 0.0f, 1.0e4f});
        Step(3);
        EXPECT_EQ(Body("Ball").GetLinearVelocity(), Vec3{});

        PhysicsSimulation::GetInstance().SetPaused(false);
        Step();
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().x, 10.0f, kNear);
        EXPECT_FLOAT_EQ(Body("Ball").GetLinearVelocity().y, 0.0f);
        EXPECT_FLOAT_EQ(Body("Ball").GetAngularVelocity().z, 0.0f);
    }

    TEST_F(PhysicsPushTest, ForcesGivenWhileNoWorldStepsAreDroppedAndImpulsesWait) {
        ASSERT_NO_FATAL_FAILURE(Load(BallNode("Ball", 0.0f, 0.0f)));
        // A ball of radius 20 units, 0.2 m, at a density of 1: about 0.1257 kg
        const float impulse = 0.1257f * 100.0f;
        const auto push = [&](int times) {
            for (int i = 0; i < times; ++i) {
                Body("Ball").AddForce({impulse * kStepsPerSecond, 0.0f, 0.0f});
                Body("Ball").AddTorque({1.0e6f, 1.0e6f, 1.0e6f});
            }
        };

        // No world component yet
        push(8);
        Body("Ball").AddImpulse({impulse, 0.0f, 0.0f});
        Insert(kStillWorld);
        Step();
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().x, 100.0f, 1.0f);
        EXPECT_NEAR(Body("Ball").GetAngularVelocity().z, 0.0f, kNear);

        auto& world = Component<PhysicsWorld2DComponent>("World");
        world.SetEnabled(false);
        push(8);
        Body("Ball").AddImpulse({impulse, 0.0f, 0.0f});
        Step(2);
        world.SetEnabled(true);
        Step();
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().x, 200.0f, 2.0f);
        EXPECT_NEAR(Body("Ball").GetAngularVelocity().z, 0.0f, kNear);
    }

    TEST_F(PhysicsPushTest, ForcesAreDroppedAfterBox2dHadNoPlaceForTheWorld) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld, BallNode("Ball", 0.0f, 0.0f))));
        Vector<b2WorldId> taken;
        const b2WorldDef definition = b2DefaultWorldDef();
        for (b2WorldId world = b2CreateWorld(&definition); B2_IS_NON_NULL(world); world = b2CreateWorld(&definition)) {
            taken.push_back(world);
        }
        LogRecorder log;
        Step();
        for (int i = 0; i < 8; ++i) {
            Body("Ball").AddForce({0.1257f * 100.0f * kStepsPerSecond, 0.0f, 0.0f});
        }

        for (const b2WorldId world : taken) {
            b2DestroyWorld(world);
        }
        Step();

        ASSERT_TRUE(Physics().IsBuilt());
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().x, 0.0f, kNear);
    }

    TEST_F(PhysicsPushTest, NoPushReachesBox2DUnchecked) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld, BallNode("Ball", 0.0f, 0.0f))));
        Step();
        LogRecorder log;

        Body("Ball").AddImpulse({kNan, 0.0f, 0.0f});
        Body("Ball").AddForce({0.0f, std::numeric_limits<float>::infinity(), 0.0f});
        Step();
        EXPECT_EQ(Body("Ball").GetLinearVelocity(), Vec3{});
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Ball", "is not a number"}), 1u);

        for (int i = 0; i < 4; ++i) {
            Body("Ball").AddImpulse({kHuge, kHuge, 0.0f});
            Body("Ball").AddForce({kHuge, -kHuge, 0.0f});
            Body("Ball").AddTorque({0.0f, 0.0f, kHuge});
            Step();
        }
        EXPECT_TRUE(IsFinite(Body("Ball").GetLinearVelocity()));
        EXPECT_TRUE(IsFinite(Body("Ball").GetAngularVelocity()));
        EXPECT_GT(Body("Ball").GetLinearVelocity().x, 0.0f);
        const Vec2 position = PositionOf("Ball");
        EXPECT_TRUE(std::isfinite(position.x) && std::isfinite(position.y));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Ball", "cut short"}), 1u);
    }

    TEST_F(PhysicsPush3DTest, AnImpulseAForceAndATorqueActInSceneUnits) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kScaledWorld3D, Ball3D("Ball", 0.0f))));
        Step();
        const float mass = Mass("Ball");

        Body("Ball").AddImpulse({mass * 1.0f, mass * 2.0f, mass * 3.0f});
        Step();
        Vec3 velocity = Body("Ball").GetLinearVelocity();
        EXPECT_NEAR(velocity.x, 1.0f, kNear);
        EXPECT_NEAR(velocity.y, 2.0f, kNear);
        EXPECT_NEAR(velocity.z, 3.0f, kNear);

        for (int i = 0; i < 4; ++i) {
            Body("Ball").AddForce({mass * kStepsPerSecond, 0.0f, 0.0f});
            Step();
        }
        Step(4);
        // Jolt's damping takes a little of a speed every step
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().x, 5.0f, 0.01f);

        const float perInertia = JoltBody("Ball").GetMotionProperties()->GetInverseInertiaDiagonal().GetY();
        const float units = 2.0f;
        Body("Ball").AddTorque({0.0f, 2.0f * kStepsPerSecond * units * units / perInertia, 0.0f});
        Step();
        EXPECT_NEAR(Body("Ball").GetAngularVelocity().y, 2.0f, 0.01f);
        EXPECT_NEAR(Body("Ball").GetAngularVelocity().x, 0.0f, kNear);
    }

    TEST_F(PhysicsPush3DTest, APushWaitsForTheBodyAndWakesASleepingOne) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 0.5f))));
        // A ball of radius 0.5 at a density of 1: about 0.5236 kg
        Body("Ball").AddImpulse({0.5236f * 2.0f, 0.0f, 0.0f});
        Step();
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().x, 2.0f, 0.1f);

        SceneNode& late = Insert(Ball3D("Late", 5.0f));
        Require(late.GetComponent<RigidBodyComponent>()).AddImpulse({0.0f, 0.5236f * 10.0f, 0.0f});
        Step();
        EXPECT_GT(Body("Late").GetLinearVelocity().y, 9.0f);

        Body("Ball").SetLinearVelocity({});
        Body("Ball").SetAngularVelocity({});
        Step(2 * kSettleSteps);
        ASSERT_FALSE(Body("Ball").IsAwake());
        Body("Ball").AddForce({0.0f, 100.0f, 0.0f});
        Step();
        EXPECT_TRUE(Body("Ball").IsAwake());

        Step(2 * kSettleSteps);
        ASSERT_FALSE(Body("Ball").IsAwake());
        Body("Ball").AddImpulse({0.0f, 3.0f, 0.0f});
        Step();
        EXPECT_TRUE(Body("Ball").IsAwake());
        EXPECT_GT(Body("Ball").GetLinearVelocity().y, 1.0f);
    }

    TEST_F(PhysicsPush3DTest, ABodyThatIsNotDynamicIgnoresAPushAndAPausedWorldDropsAForce) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kScaledWorld3D, Ball3D("Ball", 0.0f), Ball3D("Static", 4.0f, R"(bodyType="Static")"), Ball3D("Kinematic", 8.0f, R"(bodyType="Kinematic")"))));
        Step();
        const float mass = Mass("Ball");

        for (const StringView node : {"Static", "Kinematic"}) {
            Body(node).AddImpulse({10.0f, 0.0f, 0.0f});
            Body(node).AddForce({10.0f, 0.0f, 0.0f});
            Body(node).AddTorque({0.0f, 0.0f, 10.0f});
        }
        PhysicsSimulation::GetInstance().SetPaused(true);
        Body("Ball").AddImpulse({mass, 0.0f, 0.0f});
        Body("Ball").AddForce({0.0f, 1.0e4f, 0.0f});
        Step(2);
        PhysicsSimulation::GetInstance().SetPaused(false);
        Step();

        EXPECT_EQ(Body("Static").GetLinearVelocity(), Vec3{});
        EXPECT_EQ(Body("Kinematic").GetLinearVelocity(), Vec3{});
        EXPECT_EQ(Body("Kinematic").GetAngularVelocity(), Vec3{});
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().x, 1.0f, 0.01f);
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().y, 0.0f, kNear);
    }

    TEST_F(PhysicsPush3DTest, ForcesGivenWhileNoWorldStepsAreDroppedAndImpulsesWait) {
        ASSERT_NO_FATAL_FAILURE(Load(Ball3D("Ball", 0.0f)));
        const float impulse = 1.0f;
        const auto push = [&] {
            for (int i = 0; i < 8; ++i) {
                Body("Ball").AddForce({impulse * kStepsPerSecond, 0.0f, 0.0f});
                Body("Ball").AddTorque({0.0f, 0.0f, 1.0e3f});
            }
        };

        // No world component yet
        push();
        Body("Ball").AddImpulse({impulse, 0.0f, 0.0f});
        Insert(kScaledWorld3D);
        Step();
        const float first = Body("Ball").GetLinearVelocity().x;
        EXPECT_NEAR(first, impulse / Mass("Ball"), 0.01f * first);
        EXPECT_NEAR(Body("Ball").GetAngularVelocity().z, 0.0f, kNear);

        auto& world = Component<PhysicsWorld3DComponent>("World3D");
        world.SetEnabled(false);
        push();
        Body("Ball").AddImpulse({impulse, 0.0f, 0.0f});
        Step(2);
        world.SetEnabled(true);
        Step();
        EXPECT_NEAR(Body("Ball").GetLinearVelocity().x, 2.0f * first, 0.02f * first);
        EXPECT_NEAR(Body("Ball").GetAngularVelocity().z, 0.0f, kNear);
    }

    TEST_F(PhysicsPush3DTest, NoPushReachesJoltUnchecked) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, Ball3D("Ball", 0.0f))));
        Step();
        LogRecorder log;

        Body("Ball").AddTorque({0.0f, kNan, 0.0f});
        for (int i = 0; i < 4; ++i) {
            Body("Ball").AddImpulse({kHuge, kHuge, -kHuge});
            Body("Ball").AddForce({kHuge, -kHuge, kHuge});
            Body("Ball").AddTorque({kHuge, kHuge, kHuge});
            Step();
        }

        EXPECT_TRUE(IsFinite(Body("Ball").GetLinearVelocity()));
        EXPECT_TRUE(IsFinite(Body("Ball").GetAngularVelocity()));
        EXPECT_GT(Body("Ball").GetLinearVelocity().x, 0.0f);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Ball", "is not a number"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Ball", "cut short"}), 1u);
    }

}  // namespace BECore::Tests
