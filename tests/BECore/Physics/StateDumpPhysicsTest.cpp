// The velocities of bodies and characters through a state dump: a load gives a body what it had reached and leaves the velocity fields as they are written.

#include <BECore/Dump/AppDump.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Physics/Components/CharacterControllerComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSteps = 20;
        /// What the metres of a world of 100 units lose on the way through a file of scene units
        constexpr float kScaledTolerance = 1.0e-2f;

        /// A world whose scene units are metres, so no number is rounded on the way to Box2D and back
        constexpr StringView kMetreWorld = R"(<node name="World"><components><component type="PhysicsWorld2DComponent" unitsPerMeter="1"/></components></node>)";

        /// A ball far from the others, with the attributes @p body and the elements @p velocities of its body
        String FlyingBall(StringView name, float x, StringView body = {}, StringView velocities = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="1"/><component type="RigidBodyComponent" {}>{}</component>
                <component type="SphereColliderComponent" radius="0.5"/></components></node>)",
                          name, x, body, velocities);
        }

        constexpr StringView kThrown = R"(<linearVelocity x="3" y="-4"/>)";
        constexpr StringView kSpun = R"(<linearVelocity x="3" y="-4"/><angularVelocity x="0.7" y="0.3" z="2"/>)";

        constexpr StringView kWalker = R"(<node name="Walker"><components><component type="TransformComponent" x="0" y="20"/><component type="CharacterControllerComponent">
            <moveVelocity x="1" y="0" z="0"/></component><component type="CapsuleColliderComponent" radius="0.4" height="1.8"/></components></node>)";

        /// @p dump with the first @p from after its first run state replaced by @p to
        String EditedRunState(String dump, StringView from, StringView to) {
            const size_t at = dump.find(from.data(), dump.find("<runState>"), from.size());
            EXPECT_NE(at, String::npos) << from.data() << " is in no run state of " << dump.c_str();
            if (at != String::npos) {
                dump.replace(at, from.size(), to.data(), to.size());
            }
            return dump;
        }

    }  // namespace

    /// The physics fixture @p TBase with a play session that loads dumps into its scenes
    template <typename TBase>
    class StateDumpPhysicsFixture : public TBase {
    protected:
        void SetUp() override {
            TBase::SetUp();
            CoreManager::GetSceneEditHistory().Clear();
        }

        void TearDown() override {
            _session.Reset();
            EngineEnvironment::UseSceneManager({});
            CoreManager::GetSceneEditHistory().Clear();
            TBase::TearDown();
        }

        void Start(StringView nodes) {
            ASSERT_NO_FATAL_FAILURE(this->Load(nodes));
            EngineEnvironment::UseSceneManager(this->_manager);
        }

        String Dump() const {
            const auto text = SerializeStateDump(CaptureStateDump("TestApp", *this->_manager));
            EXPECT_TRUE(text.has_value());
            return text.value_or(String{});
        }

        void LoadDump(const String& text) {
            const auto dump = ParseStateDump({reinterpret_cast<const uint8_t*>(text.data()), text.size()}, "TestApp");
            ASSERT_TRUE(dump.has_value()) << dump.error().detail.c_str();
            const auto loaded = LoadStateDump(*dump, _session);
            ASSERT_TRUE(loaded.has_value()) << loaded.error().detail.c_str();
        }

        /// Steps to the middle of a flight, dumps, steps on, dumps, loads the first and takes the same steps: the last two dumps are one text
        void ExpectTheSameAfterALoad() {
            this->Step(kSteps);
            const String first = Dump();
            this->Step(kSteps);
            const String second = Dump();
            EXPECT_NE(second, first);

            ASSERT_NO_FATAL_FAILURE(LoadDump(first));
            EXPECT_EQ(Dump(), first);
            this->Step(kSteps);

            EXPECT_EQ(Dump(), second);
        }

        RigidBodyComponent& Body(StringView node) const {
            return this->template Component<RigidBodyComponent>(node);
        }

        /// The root node is not made anew by a load, so with a world of the class @p TWorld on it the body it holds is not either
        template <typename TWorld>
        void ExpectTheBodyOfTheRootToTakeItsVelocityAtOnce() {
            ASSERT_NO_FATAL_FAILURE(Start({}));
            SceneNode& root = this->Main().GetRootNode();
            root.AddComponent(New<TransformComponent>());
            root.AddComponent(New<TWorld>());
            root.AddComponent(New<RigidBodyComponent>());
            const IntrusivePtr<SphereColliderComponent> collider = New<SphereColliderComponent>();
            collider->SetRadius(1.0f);
            root.AddComponent(collider);
            this->Step(kSteps);
            const RigidBodyComponent& body = Require(root.GetComponent<RigidBodyComponent>());
            const Vec3 reached = body.GetLinearVelocity();
            ASSERT_NE(reached.y, 0.0f);
            const String dumped = Dump();
            this->Step(kSteps);

            ASSERT_NO_FATAL_FAILURE(LoadDump(dumped));

            EXPECT_EQ(body.GetLinearVelocity(), reached);
            EXPECT_FALSE(body.GetHeldLinearVelocity().has_value());
        }

        PlaySession _session;
    };

    using StateDumpPhysicsTest = StateDumpPhysicsFixture<PhysicsSceneTest>;
    using StateDumpPhysics3DTest = StateDumpPhysicsFixture<PhysicsScene3DTest>;

    TEST_F(StateDumpPhysicsTest, FreeFlightGoesOnBitForBit) {
        ASSERT_NO_FATAL_FAILURE(Start(String(kMetreWorld) + FlyingBall("Thrown", 0.0f, {}, kThrown) + FlyingBall("Dropped", 10.0f) + FlyingBall("Carried", 20.0f, R"(bodyType="Kinematic")", kThrown)));

        ExpectTheSameAfterALoad();
    }

    TEST_F(StateDumpPhysicsTest, TheVelocityReachedComesBackAndTheFieldStays) {
        ASSERT_NO_FATAL_FAILURE(Start(String(kMetreWorld) + FlyingBall("Thrown", 0.0f, {}, kSpun)));
        Step(kSteps);
        const Vec3 linear = Body("Thrown").GetLinearVelocity();
        const Vec3 angular = Body("Thrown").GetAngularVelocity();
        ASSERT_NE(linear.y, -4.0f);
        const String dumped = Dump();
        Step(kSteps);

        ASSERT_NO_FATAL_FAILURE(LoadDump(dumped));

        // No step has made a body yet
        EXPECT_EQ(Body("Thrown").GetLinearVelocity(), linear);
        EXPECT_EQ(Body("Thrown").GetAngularVelocity(), angular);
        EXPECT_EQ(Body("Thrown").GetSettings().linearVelocity, (Vec3{3.0f, -4.0f, 0.0f}));
        Step();
        EXPECT_EQ(Body("Thrown").GetLinearVelocity().x, linear.x);
        EXPECT_GT(Body("Thrown").GetLinearVelocity().y, linear.y);
        EXPECT_EQ(Body("Thrown").GetSettings().linearVelocity, (Vec3{3.0f, -4.0f, 0.0f}));
    }

    TEST_F(StateDumpPhysicsTest, AWorldOfManyUnitsAMetreGoesOnCloseToWhereItWas) {
        ASSERT_NO_FATAL_FAILURE(Start(String(kWorld) + BallNode("Thrown", 100.0f, 100.0f)));
        Body("Thrown").SetLinearVelocity({130.0f, -70.0f, 0.0f});
        Step(kSteps);
        const String dumped = Dump();
        Step(kSteps);
        const Vec2 position = PositionOf("Thrown");
        const Vec3 velocity = Body("Thrown").GetLinearVelocity();

        ASSERT_NO_FATAL_FAILURE(LoadDump(dumped));
        Step(kSteps);

        EXPECT_NEAR(PositionOf("Thrown").x, position.x, kScaledTolerance);
        EXPECT_NEAR(PositionOf("Thrown").y, position.y, kScaledTolerance);
        EXPECT_NEAR(Body("Thrown").GetLinearVelocity().x, velocity.x, kScaledTolerance);
        EXPECT_NEAR(Body("Thrown").GetLinearVelocity().y, velocity.y, kScaledTolerance);
    }

    TEST_F(StateDumpPhysicsTest, AWriteAfterALoadWinsOverWhatTheDumpHeld) {
        ASSERT_NO_FATAL_FAILURE(Start(String(kMetreWorld) + FlyingBall("Set", 0.0f, {}, kThrown) + FlyingBall("Written", 10.0f, {}, kThrown) + FlyingBall("Edited", 20.0f, {}, kThrown)));
        Step(kSteps);
        const float reached = Body("Edited").GetLinearVelocity().y;

        ASSERT_NO_FATAL_FAILURE(LoadDump(Dump()));
        // The value of the field again, which a write of it still wins with
        Body("Set").SetLinearVelocity({3.0f, -4.0f, 0.0f});
        Body("Written").OnPropertyWritten("linearVelocity");
        // An inspector names no field: what it left alone is kept
        Body("Edited").OnPropertyWritten({});

        EXPECT_EQ(Body("Set").GetLinearVelocity().y, -4.0f);
        EXPECT_EQ(Body("Written").GetLinearVelocity().y, -4.0f);
        EXPECT_EQ(Body("Edited").GetLinearVelocity().y, reached);
    }

    TEST_F(StateDumpPhysicsTest, ABodyThatStaysThroughTheLoadTakesTheVelocityAtOnce) {
        ExpectTheBodyOfTheRootToTakeItsVelocityAtOnce<PhysicsWorld2DComponent>();
    }

    TEST_F(StateDumpPhysics3DTest, ABodyThatStaysThroughTheLoadTakesTheVelocityAtOnce) {
        ExpectTheBodyOfTheRootToTakeItsVelocityAtOnce<PhysicsWorld3DComponent>();
    }

    TEST_F(StateDumpPhysics3DTest, FreeFlightGoesOnBitForBit) {
        ASSERT_NO_FATAL_FAILURE(Start(String(kWorld3D) + FlyingBall("Thrown", 0.0f, {}, kThrown) + FlyingBall("Dropped", 10.0f) + FlyingBall("Carried", 20.0f, R"(bodyType="Kinematic")", kSpun) +
                                      FlyingBall("Spun", 30.0f, {}, kSpun) + String(kWalker)));

        ExpectTheSameAfterALoad();
    }

    TEST_F(StateDumpPhysics3DTest, ACharacterKeepsItsFallAndTheFieldStays) {
        ASSERT_NO_FATAL_FAILURE(Start(String(kWorld3D) + String(kWalker)));
        Step(kSteps);
        const String dumped = Dump();
        Step();
        const float falling = Component<CharacterControllerComponent>("Walker").GetVelocity().y;
        ASSERT_LT(falling, -1.0f);

        ASSERT_NO_FATAL_FAILURE(LoadDump(dumped));
        Step();

        const CharacterControllerComponent& walker = Component<CharacterControllerComponent>("Walker");
        EXPECT_EQ(walker.GetVelocity().y, falling);
        EXPECT_EQ(walker.GetMoveVelocity(), (Vec3{1.0f, 0.0f, 0.0f}));
    }

    TEST_F(StateDumpPhysics3DTest, AJumpThatNoStepHasTakenIsTakenAfterALoad) {
        ASSERT_NO_FATAL_FAILURE(Start(String(kWorld3D) + ContactFloor3D() +
                                      R"(<node name="Walker"><components><component type="TransformComponent" y="0.9"/><component type="CharacterControllerComponent"/>
                                      <component type="CapsuleColliderComponent" radius="0.4" height="1.8"/></components></node>)"));
        Step(kStepsPerSecond);
        ASSERT_EQ(Component<CharacterControllerComponent>("Walker").GetGroundState(), CharacterGroundState::OnGround);
        Component<CharacterControllerComponent>("Walker").Jump(5.0f);
        const String dumped = Dump();

        ASSERT_NO_FATAL_FAILURE(LoadDump(dumped));
        EXPECT_EQ(Dump(), dumped);
        Step();

        EXPECT_GT(Component<CharacterControllerComponent>("Walker").GetVelocity().y, 1.0f);
    }

    // Jolt asserts on a velocity above its cap, so what an edited file holds is checked as a field is
    TEST_F(StateDumpPhysics3DTest, AVelocityOfAnEditedDumpPassesTheRulesOfAField) {
        ASSERT_NO_FATAL_FAILURE(Start(String(kWorld3D) + FlyingBall("Dropped", 0.0f)));
        Step();

        ASSERT_NO_FATAL_FAILURE(LoadDump(EditedRunState(Dump(), R"(x="0")", R"(x="1e30")")));
        Step();

        EXPECT_LE(Body("Dropped").GetLinearVelocity().x, PhysicsLimits::kMaxSpeed);
        EXPECT_GT(Body("Dropped").GetLinearVelocity().x, 0.0f);
    }

    TEST_F(StateDumpPhysicsTest, AVelocityThatIsNotWholeRefusesTheDump) {
        ASSERT_NO_FATAL_FAILURE(Start(String(kMetreWorld) + FlyingBall("Dropped", 0.0f)));
        Step();
        const String edited = EditedRunState(Dump(), R"(x="0")", "");

        const auto dump = ParseStateDump({reinterpret_cast<const uint8_t*>(edited.data()), edited.size()}, "TestApp");
        ASSERT_TRUE(dump.has_value()) << dump.error().detail.c_str();

        EXPECT_FALSE(LoadStateDump(*dump, _session).has_value());
    }

    TEST_F(StateDumpPhysics3DTest, ADisabledBodyStartsWithItsFieldsWhenItIsSwitchedOn) {
        ASSERT_NO_FATAL_FAILURE(Start(String(kWorld3D) + FlyingBall("Thrown", 0.0f, {}, kThrown)));
        Step(kSteps);
        const String dumped = Dump();

        ASSERT_NO_FATAL_FAILURE(LoadDump(dumped));
        // Switched off before a step made the body: what the dump held goes with the body
        Body("Thrown").SetEnabled(false);
        EXPECT_EQ(Body("Thrown").GetLinearVelocity().y, -4.0f);
        Step();
        Body("Thrown").SetEnabled(true);

        EXPECT_EQ(Body("Thrown").GetLinearVelocity().y, -4.0f);
    }

}  // namespace BECore::Tests
