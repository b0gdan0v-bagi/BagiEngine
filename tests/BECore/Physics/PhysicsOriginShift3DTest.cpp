// A 3D physics world through an origin shift (BECore/Scene/Origin): what it simulates goes on as without one

#include <BECore/Logger/LogEvent.h>
#include <BECore/Physics/PhysicsRopeTestSupport.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Scene/Origin/OriginShiftComponent.h>
#include <Common/LogRecorder.h>
#include <Events/SceneEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Physics/Components/CharacterControllerComponent.h>
#include <Physics/Components/DistanceJointComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/RopeComponent.h>

namespace BECore::Tests {

    namespace {

        /// Where the scenes are authored, and how far a shift asked for there moves them: a multiple of the step of kFocus, so it is the offset
        constexpr float kFar = 2048.0f;
        /// What float rounding at kFar leaves between a run with a shift and one without
        constexpr double kSame = 0.01;

        constexpr StringView kFocus = R"(<node name="Focus"><components><component type="TransformComponent"/><component type="OriginShiftComponent" shiftDistance="1000"/></components></node>)";

        /// A node at (kFar + @p x, @p y, 0) with the components @p components and the nodes @p children
        String At(StringView name, float x, float y, StringView components, StringView children = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/>{}</components><children>{}</children></node>)", name, kFar + x, y, components, children);
        }

        String Box(StringView name, float x, float y, StringView size, StringView body = {}, StringView collider = {}) {
            return At(name, x, y, Format(R"(<component type="RigidBodyComponent" {}/><component type="BoxColliderComponent" {}>{}</component>)", body, collider, size));
        }

        String Floor() {
            return Box("Floor", 0.0f, -0.5f, R"(<size x="100" y="1" z="20"/>)", R"(bodyType="Static")");
        }

        String Ball(StringView name, float x, float y, StringView body = {}, StringView fields = {}) {
            return At(name, x, y, Format(R"(<component type="RigidBodyComponent" {}>{}</component><component type="SphereColliderComponent" radius="0.5"/>)", body, fields));
        }

        /// A character whose capsule stands with its position 0.9 over what it stands on, with the attributes @p controller and @p fields under them
        String Hero(float x, float y, StringView controller = {}, StringView fields = {}) {
            return At("Hero", x, y,
                      Format(R"(<component type="CharacterControllerComponent" {}>{}</component><component type="CapsuleColliderComponent" radius="0.3" height="1.8"/>)", controller, fields));
        }

        String NamedRope(StringView name, StringView start, StringView end, float length) {
            return Format(R"(<node name="{}"><components><component type="RopeComponent" length="{}"><start node="{}"/><end node="{}"/></component></components></node>)", name, length, start, end);
        }

        struct BodyState {
            Vec3d place;
            Quat rotation;
            Vec3 linear;
            Vec3 angular;
        };

        class ShiftHandler : public SubscriptionHolder {
        public:
            explicit ShiftHandler(MoveOnlyFunction<void()> heard) : _heard(eastl::move(heard)) {
                Subscribe<SceneEvents::SceneOriginShiftedEvent, &ShiftHandler::OnShift>(this);
            }

        private:
            void OnShift(const SceneEvents::SceneOriginShiftedEvent& /*event*/) {
                _heard();
            }

            MoveOnlyFunction<void()> _heard;
        };

        class PhysicsOriginShift3DTest : public PhysicsContactScene3DTest {
        protected:
            void LoadScene(StringView nodes, StringView focus = kFocus) {
                _manager.Reset();
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, focus, nodes)));
            }

            /// The next frame shifts the origin by @p x
            void AskForShift(float x = kFar) {
                Component<TransformComponent>("Focus").SetPosition({x, 0.0f, 0.0f});
            }

            /// Of a node with no transform above it
            Vec3d PlaceOf(StringView node) const {
                return Main().ToPlace(Component<TransformComponent>(node).GetPosition());
            }

            JPH::BodyID BodyOf(StringView node) const {
                return const_cast<PhysicsWorld3DState&>(Physics3D().GetState()).bodies.Get(Component<RigidBodyComponent>(node)).body;
            }

            /// Where Jolt has the body, in scene positions of a world of one unit a metre
            Vec3 JoltPositionOf(StringView node) const {
                const JPH::Vec3 position = JPH::Vec3(JoltSystem().GetBodyInterface().GetPosition(BodyOf(node)));
                return {position.GetX(), position.GetY(), position.GetZ()};
            }

            /// Where Jolt has the body the rest of the world meets in place of the character Hero
            float HeroBodyX() const {
                const PhysicsCharacterRecord3D& record = const_cast<PhysicsWorld3DState&>(Physics3D().GetState()).characters.Get(Component<CharacterControllerComponent>("Hero"));
                return JoltSystem().GetBodyInterface().GetPosition(record.character->GetInnerBodyID()).GetX();
            }

            BodyState StateOf(StringView node) const {
                const RigidBodyComponent& body = Component<RigidBodyComponent>(node);
                return {PlaceOf(node), Component<TransformComponent>(node).GetRotation(), body.GetLinearVelocity(), body.GetAngularVelocity()};
            }

            size_t CountContacts() const {
                size_t count = 0;
                for (const PhysicsContactKind kind :
                     {PhysicsContactKind::BeginTouch, PhysicsContactKind::EndTouch, PhysicsContactKind::Hit, PhysicsContactKind::SensorBegin, PhysicsContactKind::SensorEnd}) {
                    count += Contacts(kind).size();
                }
                return count;
            }

            static void ExpectNear(const Vec3d& actual, const Vec3d& expected, double tolerance = kSame) {
                EXPECT_NEAR(actual.x, expected.x, tolerance);
                EXPECT_NEAR(actual.y, expected.y, tolerance);
                EXPECT_NEAR(actual.z, expected.z, tolerance);
            }

            static void ExpectNear(const Vec3& actual, const Vec3& expected, float tolerance = static_cast<float>(kSame)) {
                EXPECT_NEAR(actual.x, expected.x, tolerance);
                EXPECT_NEAR(actual.y, expected.y, tolerance);
                EXPECT_NEAR(actual.z, expected.z, tolerance);
            }

            static void ExpectSame(const BodyState& actual, const BodyState& expected) {
                ExpectNear(actual.place, expected.place);
                ExpectNear(actual.linear, expected.linear);
                ExpectNear(actual.angular, expected.angular);
                EXPECT_NEAR(actual.rotation.x, expected.rotation.x, kSame);
                EXPECT_NEAR(actual.rotation.y, expected.rotation.y, kSame);
                EXPECT_NEAR(actual.rotation.z, expected.rotation.z, kSame);
                EXPECT_NEAR(actual.rotation.w, expected.rotation.w, kSame);
            }
        };

    }  // namespace

    TEST_F(PhysicsOriginShift3DTest, ARollingBallGoesOnAsWithoutTheShift) {
        const String scene = Format("{}{}", Floor(), Ball("Ball", -10.0f, 0.5f, {}, R"(<linearVelocity x="4" y="0" z="0"/><angularVelocity x="0" y="0" z="-8"/>)"));
        constexpr int kBefore = 32;
        constexpr int kAfter = 64;
        const auto run = [this, &scene](bool shift, BodyState& state, size_t& contacts) {
            ASSERT_NO_FATAL_FAILURE(LoadScene(scene));
            Step(kBefore);
            if (shift) {
                AskForShift();
            }
            contacts = 0;
            for (int i = 0; i < kAfter; ++i) {
                Step();
                contacts += CountContacts();
            }
            state = StateOf("Ball");
        };
        BodyState without;
        BodyState with;
        size_t contactsWithout = 0;
        size_t contactsWith = 0;
        ASSERT_NO_FATAL_FAILURE(run(false, without, contactsWithout));
        const LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(run(true, with, contactsWith));

        ASSERT_EQ(Main().GetOrigin().x, static_cast<double>(kFar));
        ASSERT_GT(without.linear.x, 1.0f) << "the ball still rolls";
        ExpectSame(with, without);
        EXPECT_EQ(contactsWith, contactsWithout);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"origin shift"}), 0u) << "the 2D system of a 3D scene has no world to speak for";
    }

    TEST_F(PhysicsOriginShift3DTest, ASleepingStackStaysAsleepAndInPlace) {
        constexpr StringView kCube = R"(<size x="1" y="1" z="1"/>)";
        // A box of a RectComponent is laid out on the screen in a 2D scene, and is a place in this one
        const String sized = At("Sized", 0.0f, 2.5f, R"(<component type="RectComponent" width="1" height="1"/><component type="RigidBodyComponent"/><component type="BoxColliderComponent"/>)");
        const String off = Box("Off", 5.0f, 3.0f, kCube, R"(enabled="false")");
        ASSERT_NO_FATAL_FAILURE(LoadScene(Format("{}{}{}{}{}", Floor(), Box("Low", 0.0f, 0.5f, kCube), Box("Mid", 0.0f, 1.5f, kCube), sized, off)));
        Step(kSettleSteps);
        constexpr Array<StringView, 3> kStack{"Low", "Mid", "Sized"};
        Array<Vec3d, 3> places;
        for (size_t i = 0; i < kStack.size(); ++i) {
            ASSERT_FALSE(Component<RigidBodyComponent>(kStack[i]).IsAwake()) << kStack[i].data();
            places[i] = PlaceOf(kStack[i]);
        }

        AskForShift();
        for (int step = 0; step < kStepsPerSecond; ++step) {
            Step();
            EXPECT_EQ(CountContacts(), 0u);
        }

        ASSERT_EQ(Main().GetOrigin().x, static_cast<double>(kFar));
        for (size_t i = 0; i < kStack.size(); ++i) {
            EXPECT_FALSE(Component<RigidBodyComponent>(kStack[i]).IsAwake()) << kStack[i].data();
            EXPECT_EQ(PlaceOf(kStack[i]), places[i]) << kStack[i].data() << ": nothing wrote its transform";
            ExpectNear(JoltPositionOf(kStack[i]), Component<TransformComponent>(kStack[i]).GetPosition(), 0.001f);
        }

        Component<RigidBodyComponent>("Off").SetEnabled(true);
        ExpectNear(JoltPositionOf("Off"), Component<TransformComponent>("Off").GetPosition(), 0.001f);
    }

    TEST_F(PhysicsOriginShift3DTest, ARestingContactGivesNoEndAndNoBegin) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(Format("{}{}", Floor(), Ball("Ball", 0.0f, 0.5f, R"(sleepAllowed="false")"))));
        Step(kSettleSteps);
        const Vec3d place = PlaceOf("Ball");

        AskForShift();
        for (int step = 0; step < kStepsPerSecond; ++step) {
            Step();
            EXPECT_EQ(CountContacts(), 0u);
        }

        EXPECT_EQ(Physics3D().GetState().touching.size(), 1u);
        ExpectNear(PlaceOf("Ball"), place, 0.001);
        EXPECT_NEAR(Physics3D().GetState().touching.front().point.x, 0.0f, 0.1f);
    }

    TEST_F(PhysicsOriginShift3DTest, TheContactsOfTheLastStepSayScenePositions) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(Format("{}{}", Floor(), Ball("Ball", 3.0f, 2.0f))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::Hit));
        const float began = Contacts(PhysicsContactKind::BeginTouch)[0].point.x;
        const float hit = Contacts(PhysicsContactKind::Hit)[0].point.x;
        float beganAfter = 0.0f;
        float hitAfter = 0.0f;
        const ShiftHandler handler([this, &beganAfter, &hitAfter] {
            beganAfter = Contacts(PhysicsContactKind::BeginTouch)[0].point.x;
            hitAfter = Contacts(PhysicsContactKind::Hit)[0].point.x;
        });

        AskForShift();
        Step();

        EXPECT_EQ(beganAfter, began - kFar);
        EXPECT_EQ(hitAfter, hit - kFar);
    }

    TEST_F(PhysicsOriginShift3DTest, AJointAndASensorWithAVisitorGoOn) {
        const String pivot = At("Pivot", 0.0f, 8.0f, R"(<component type="RigidBodyComponent" bodyType="Static"/>)");
        const String joint = R"(<node name="Arm"><components><component type="DistanceJointComponent" bodyA="Pivot" bodyB="Bob"/></components></node>)";
        const String zone = Box("Zone", 10.0f, 1.0f, R"(<size x="4" y="2" z="4"/>)", R"(bodyType="Static")", R"(sensor="true")");
        const String scene = Format("{}{}{}{}{}{}", Floor(), pivot, Ball("Bob", 3.0f, 8.0f), joint, zone, Ball("Visitor", 10.0f, 0.5f, R"(sleepAllowed="false")"));
        const auto constraint = [this] {
            const PhysicsWorld3DState& state = Physics3D().GetState();
            return const_cast<PhysicsWorld3DState&>(state).joints.Get(Component<DistanceJointComponent>("Arm")).constraints.parts[0].GetPtr();
        };
        const auto run = [this, &scene, &constraint](bool shift, BodyState& state) {
            ASSERT_NO_FATAL_FAILURE(LoadScene(scene));
            Step(kStepsPerSecond / 2);
            const JPH::TwoBodyConstraint* const made = constraint();
            ASSERT_NE(made, nullptr);
            if (shift) {
                AskForShift();
            }
            for (int i = 0; i < kStepsPerSecond; ++i) {
                Step();
                EXPECT_EQ(Contacts(PhysicsContactKind::SensorBegin).size(), 0u);
                EXPECT_EQ(Contacts(PhysicsContactKind::SensorEnd).size(), 0u);
            }
            EXPECT_EQ(constraint(), made) << "made anew";
            state = StateOf("Bob");
        };
        BodyState without;
        BodyState with;
        ASSERT_NO_FATAL_FAILURE(run(false, without));
        ASSERT_NO_FATAL_FAILURE(run(true, with));

        ASSERT_EQ(Main().GetOrigin().x, static_cast<double>(kFar));
        ASSERT_GT(std::abs(without.linear.x), 1.0f) << "the pendulum swings";
        ExpectSame(with, without);
    }

    TEST_F(PhysicsOriginShift3DTest, AWalkingCharacterGoesOnAsWithoutTheShift) {
        // It walks through the zone from before the shift to the end of the run
        const String zone = Box("Zone", 0.0f, 1.0f, R"(<size x="12" y="2" z="4"/>)", R"(bodyType="Static")", R"(sensor="true")");
        const String scene = Format("{}{}{}", Floor(), zone, Hero(-4.0f, 0.9f, {}, R"(<moveVelocity x="2" y="0" z="0"/>)"));
        struct Walk {
            Vec3d place;
            Vec3 velocity;
        };
        const auto run = [this, &scene](bool shift, Walk& walk) {
            ASSERT_NO_FATAL_FAILURE(LoadScene(scene));
            Step(kStepsPerSecond);
            const CharacterControllerComponent& hero = Component<CharacterControllerComponent>("Hero");
            ASSERT_EQ(hero.GetGroundState(), CharacterGroundState::OnGround);
            CharacterGroundState state = CharacterGroundState::InAir;
            const SceneNode* ground = nullptr;
            const float before = HeroBodyX();
            float shifted = 0.0f;
            const ShiftHandler handler([this, &hero, &state, &ground, &shifted] {
                state = hero.GetGroundState();
                ground = hero.GetGroundNode();
                shifted = HeroBodyX();
            });
            if (shift) {
                AskForShift();
            }
            for (int i = 0; i < kStepsPerSecond; ++i) {
                Step();
                EXPECT_EQ(CountContacts(), 0u);
                EXPECT_EQ(hero.GetGroundState(), CharacterGroundState::OnGround);
            }
            if (shift) {
                EXPECT_EQ(state, CharacterGroundState::OnGround) << "as the shift left it";
                EXPECT_EQ(ground, &Node("Floor"));
                EXPECT_NEAR(shifted, before - kFar, 0.001f) << "a query before the next step finds it";
            }
            walk = {PlaceOf("Hero"), hero.GetVelocity()};
        };
        Walk without;
        Walk with;
        ASSERT_NO_FATAL_FAILURE(run(false, without));
        ASSERT_NO_FATAL_FAILURE(run(true, with));

        ASSERT_EQ(Main().GetOrigin().x, static_cast<double>(kFar));
        ASSERT_GT(without.velocity.x, 1.0f);
        ExpectNear(with.place, without.place);
        ExpectNear(with.velocity, without.velocity);
    }

    TEST_F(PhysicsOriginShift3DTest, ASwingingRopeGoesOnAsWithoutTheShift) {
        // Near zero with a short shift: far out, the velocity a rope takes from two places of a substep is noise in the run without one
        constexpr StringView kNearFocus = R"(<node name="Focus"><components><component type="TransformComponent"/><component type="OriginShiftComponent" shiftDistance="10"/></components></node>)";
        constexpr float kNearShift = 16.0f;
        // One hangs slack between two pins, one from a pin with its end free
        const String scene =
            Format("{}{}{}{}{}", Peg("Left", -2.0f, 5.0f), Peg("Right", 2.0f, 5.0f), Peg("Hook", 8.0f, 5.0f), NamedRope("Slack", "Left", "Right", 6.0f), NamedRope("Tail", "Hook", "", 3.0f));
        constexpr int kBefore = 16;
        // Not longer: a slack rope is chaotic, and what rounding leaves between two runs grows without bound
        constexpr int kAfter = 8;
        const auto run = [&](bool shift, Vector<Vec3d>& places) {
            ASSERT_NO_FATAL_FAILURE(LoadScene(scene, kNearFocus));
            Step(kBefore);
            // Pins that move set the ropes swinging
            Component<TransformComponent>("Right").SetPosition({1.0f, 5.5f, 0.0f});
            Component<TransformComponent>("Hook").SetPosition({9.0f, 5.0f, 0.0f});
            Step(kBefore);
            if (shift) {
                AskForShift(kNearShift);
            }
            for (int i = 0; i < kAfter; ++i) {
                Step();
                for (const StringView rope : {StringView("Slack"), StringView("Tail")}) {
                    for (const Vec3& particle : Component<RopeComponent>(rope).GetParticles()) {
                        places.push_back(Main().ToPlace(particle));
                    }
                }
            }
        };
        Vector<Vec3d> without;
        Vector<Vec3d> with;
        ASSERT_NO_FATAL_FAILURE(run(false, without));
        ASSERT_NO_FATAL_FAILURE(run(true, with));

        ASSERT_EQ(Main().GetOrigin().x, static_cast<double>(kNearShift));
        ASSERT_EQ(with.size(), without.size());
        ASSERT_FALSE(with.empty());
        for (size_t i = 0; i < with.size(); ++i) {
            ExpectNear(with[i], without[i]);
            ASSERT_FALSE(HasFailure()) << "particle record " << i;
        }
    }

    TEST_F(PhysicsOriginShift3DTest, AKinematicBodyUnderAMovedParentIsNotDriven) {
        const String plate = R"(<node name="Plate"><components><component type="TransformComponent" x="2"/><component type="RigidBodyComponent" bodyType="Kinematic"/>
            <component type="BoxColliderComponent"><size x="4" y="1" z="4"/></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(LoadScene(Format("{}{}", At("Lift", 0.0f, 0.0f, {}, plate), Ball("Rider", 2.0f, 1.0f, R"(sleepAllowed="false")"))));
        Step(kSettleSteps);
        const Vec3d rider = PlaceOf("Rider");

        AskForShift();
        Step();

        EXPECT_EQ(Component<RigidBodyComponent>("Plate").GetLinearVelocity(), Vec3{});
        EXPECT_EQ(Component<TransformComponent>("Plate").GetPosition().x, 2.0f);
        ExpectNear(JoltPositionOf("Plate"), {2.0f, 0.0f, 0.0f}, 0.001f);
        Step(kStepsPerSecond);
        ExpectNear(PlaceOf("Rider"), rider, 0.001);
    }

    TEST_F(PhysicsOriginShift3DTest, AWriteOfTheFrameOfTheShiftLandsWhereItWasWritten) {
        constexpr StringView kCube = R"(<size x="1" y="1" z="1"/>)";
        const String plate = R"(<node name="Plate"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Kinematic"/>
            <component type="BoxColliderComponent"><size x="1" y="1" z="1"/></component></components></node>)";
        const String bodies = Format("{}{}{}", Box("Crate", 0.0f, 0.0f, kCube, R"(bodyType="Static")"), Ball("Ball", 0.0f, 5.0f, R"(gravityScale="0")"), At("Lift", 0.0f, 20.0f, {}, plate));
        ASSERT_NO_FATAL_FAILURE(LoadScene(Format("{}{}", bodies, Hero(0.0f, 10.0f, R"(gravityScale="0")"))));
        Step(4);

        Component<TransformComponent>("Crate").SetPosition({kFar + 5.0f, 0.0f, 0.0f});
        Component<TransformComponent>("Ball").SetPosition({kFar + 6.0f, 5.0f, 0.0f});
        Component<TransformComponent>("Hero").SetPosition({kFar + 7.0f, 10.0f, 0.0f});
        // The parent alone: the kinematic body below is driven there
        Component<TransformComponent>("Lift").SetPosition({kFar + 0.25f, 20.0f, 0.0f});
        AskForShift();
        Step();

        ASSERT_EQ(Main().GetOrigin().x, static_cast<double>(kFar));
        EXPECT_EQ(PlaceOf("Crate").x, kFar + 5.0);
        EXPECT_EQ(PlaceOf("Ball").x, kFar + 6.0);
        EXPECT_EQ(PlaceOf("Hero").x, kFar + 7.0);
        ExpectNear(JoltPositionOf("Crate"), {5.0f, 0.0f, 0.0f}, 0.001f);
        ExpectNear(JoltPositionOf("Ball"), {6.0f, 5.0f, 0.0f}, 0.001f);
        ExpectNear(JoltPositionOf("Plate"), {0.25f, 20.0f, 0.0f}, 0.001f);
        EXPECT_EQ(Component<RigidBodyComponent>("Ball").GetLinearVelocity(), Vec3{}) << "a teleport";
    }

    TEST_F(PhysicsOriginShift3DTest, ABodyTooFarComesBackOnceTheShiftBringsItInReach) {
        // Past the reach of Jolt as authored, and a multiple of the step of the focus
        constexpr float kShift = 100352.0f;
        const String far = R"(<node name="Far"><components><component type="TransformComponent" x="100500"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="SphereColliderComponent" radius="0.5"/></components></node>)";
        const LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(LoadScene(far));
        Step();
        ASSERT_TRUE(BodyOf("Far").IsInvalid());
        LogEvent::Flush();
        ASSERT_EQ(log.Count(LogLevel::Error, {"no body"}), 1u);

        AskForShift(kShift);
        Step();

        ASSERT_FALSE(BodyOf("Far").IsInvalid());
        ExpectNear(JoltPositionOf("Far"), {100500.0f - kShift, 0.0f, 0.0f}, 0.001f);
    }

}  // namespace BECore::Tests
