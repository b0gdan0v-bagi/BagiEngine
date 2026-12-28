// The bodies of a 3D physics world: what the Jolt world makes of the nodes of a scene, how it steps them and writes them back, and what a write from
// outside does to a live body.

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyInterface.h>
// clang-format on
#include <BECore/Logger/LogEvent.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <Common/LogRecorder.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <bit>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kRest = 0.05f;  // how far a resting shape may sit from where its sides touch, in metres: Jolt lets shapes overlap by its slop
        constexpr float kPlace = 1.0e-3f;
        constexpr float kRelative = 1.0e-3f;
        constexpr float kPi = std::numbers::pi_v<float>;
        constexpr int kSettle3D = 5 * kStepsPerSecond;

        constexpr StringView kStillWorld3D = R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent"><gravity x="0" y="0" z="0"/></component></components></node>)";

        /// A floor of 20 by 1 by 20 metres whose top is at y = 0
        constexpr StringView kFloor3D = R"(<node name="Floor"><components><component type="TransformComponent" y="-0.5"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="BoxColliderComponent"><size x="20" y="1" z="20"/></component></components></node>)";

        /// A ball of radius 0.5 at (@p x, @p y, @p z), with @p body as the attributes of its body, @p inside the content of its body element, and @p more further components
        String Ball3D(StringView name, float x, float y, float z = 0.0f, StringView body = {}, StringView inside = {}, StringView more = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}"/><component type="RigidBodyComponent" {}>{}</component>
                <component type="SphereColliderComponent" radius="0.5"/>{}</components></node>)",
                          name, x, y, z, body, inside, more);
        }

        /// A box of 1 by 1 by 1 metres
        String Crate3D(StringView name, float x, float y, float z = 0.0f, StringView body = {}, StringView inside = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}"/><component type="RigidBodyComponent" {}>{}</component>
                <component type="BoxColliderComponent"><size x="1" y="1" z="1"/></component></components></node>)",
                          name, x, y, z, body, inside);
        }

        class PhysicsBody3DTest : public PhysicsScene3DTest {
        protected:
            template <typename T>
            void Write(T& component, StringView field, const PropertyValue& value) {
                ASSERT_TRUE(SetProperty(TypedRef::Of(component), field, value, {.allowInterning = true}).has_value()) << String(field).c_str();
            }

            const PhysicsBodyRecord3D& BodyRecord(StringView node) const {
                return Physics3D().GetState().bodies.Get(Component<RigidBodyComponent>(node));
            }

            /// The Jolt body of @p node, null for a node that has none (the case fails)
            const JPH::Body* FindJoltBody(StringView node) const {
                const JPH::BodyID id = BodyRecord(node).body;
                EXPECT_FALSE(id.IsInvalid()) << String(node).c_str();
                return id.IsInvalid() ? nullptr : JoltSystem().GetBodyLockInterfaceNoLock().TryGetBody(id);
            }

            JPH::EMotionType MotionTypeOf(StringView node) const {
                const JPH::Body* const body = FindJoltBody(node);
                return body != nullptr ? body->GetMotionType() : JPH::EMotionType::Static;
            }

            float LinearDampingOf(StringView node) const {
                const JPH::Body* const body = FindJoltBody(node);
                return body != nullptr ? body->GetMotionProperties()->GetLinearDamping() : -1.0f;
            }

            bool HasJoltBody(StringView node) const {
                return Physics3D().IsBuilt() && !BodyRecord(node).body.IsInvalid();
            }

            Vec3 Position3D(StringView node) const {
                return Require(Node(node).FindTransform()).GetPosition();
            }

            float MassOf(StringView node) const {
                const JPH::Body* const body = FindJoltBody(node);
                return body != nullptr ? 1.0f / body->GetMotionProperties()->GetInverseMass() : 0.0f;
            }

            /// Where the origin of the body of @p node stands, in metres
            Vec3 JoltPosition(StringView node) const {
                const JPH::Body* const body = FindJoltBody(node);
                return body != nullptr ? ToVec3(body->GetPosition() - body->GetRotation() * body->GetShape()->GetCenterOfMass()) : Vec3{};
            }

            /// The position and rotation of every node that has a body, as the hexadecimal bits of its floats
            String Bits() const {
                String lines;
                AppendBits(Main().GetRootNode(), lines);
                return lines;
            }

            static void AppendBits(const SceneNode& node, String& lines) {
                if (node.GetComponent<RigidBodyComponent>() != nullptr && node.FindTransform() != nullptr) {
                    const TransformComponent& transform = *node.FindTransform();
                    const Vec3 position = transform.GetPosition();
                    const Quat rotation = transform.GetRotation();
                    lines += Format("{} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x}\n", node.GetName().CStr(), std::bit_cast<uint32_t>(position.x), std::bit_cast<uint32_t>(position.y),
                                    std::bit_cast<uint32_t>(position.z), std::bit_cast<uint32_t>(rotation.x), std::bit_cast<uint32_t>(rotation.y), std::bit_cast<uint32_t>(rotation.z),
                                    std::bit_cast<uint32_t>(rotation.w));
                }
                for (const auto& child : node.GetChildren()) {
                    AppendBits(*child, lines);
                }
            }
        };

    }  // namespace

    TEST_F(PhysicsBody3DTest, ABallFallsOntoTheFloorAndRestsOnItWithItsNodeWrittenYUp) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, kFloor3D, Ball3D("Ball", 0.0f, 10.0f))));
        Step();
        ASSERT_TRUE(Physics3D().IsBuilt());
        EXPECT_EQ(JoltSystem().GetNumBodies(), 2u);
        EXPECT_NEAR(Position3D("Ball").y, 10.0f - 0.5f * 9.81f / (kStepsPerSecond * kStepsPerSecond), 0.01f);

        Step(kSettle3D);

        EXPECT_NEAR(Position3D("Ball").y, 0.5f, kRest);
        EXPECT_NEAR(Position3D("Ball").x, 0.0f, kPlace);
        EXPECT_NEAR(Position3D("Ball").z, 0.0f, kPlace);
        EXPECT_FALSE(Component<RigidBodyComponent>("Ball").IsAwake());
        EXPECT_EQ(Position3D("Floor").y, -0.5f);
    }

    TEST_F(PhysicsBody3DTest, ABodyOfTwoCollidersRestsWithTheMassOfBoth) {
        constexpr StringView kTop =
            R"(<node name="Top"><components><component type="TransformComponent" y="1"/><component type="SphereColliderComponent" radius="0.5" density="500"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, kFloor3D,
                                            R"(<node name="Totem"><components><component type="TransformComponent" y="2"/><component type="RigidBodyComponent"/>
                <component type="BoxColliderComponent" density="1000"><size x="1" y="1" z="1"/></component></components><children>)" +
                                                String(kTop) + "</children></node>")));
        Step();
        const float sphere = 4.0f / 3.0f * kPi * 0.5f * 0.5f * 0.5f;
        EXPECT_NEAR(MassOf("Totem"), 1000.0f + 500.0f * sphere, kRelative * 1000.0f);

        Step(kSettle3D);

        // The box sits on the floor; the ball above it is a second shape of the same body
        EXPECT_NEAR(Position3D("Totem").y, 0.5f, kRest);
        EXPECT_FALSE(Component<RigidBodyComponent>("Totem").IsAwake());
    }

    TEST_F(PhysicsBody3DTest, AKinematicBodyMovesByItsVelocityAndPushesADynamicOne) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}", kStillWorld3D, Crate3D("Pusher", -3.0f, 0.0f, 0.0f, R"(bodyType="Kinematic")", R"(<linearVelocity x="2" y="0" z="0"/>)"), Ball3D("Ball", 0.0f, 0.0f))));
        Step(3 * kStepsPerSecond);

        EXPECT_NEAR(Position3D("Pusher").x, -3.0f + 6.0f, kRest);
        EXPECT_NEAR(Position3D("Pusher").y, 0.0f, kPlace);
        // The ball rides in front of the box: half a side and a radius away
        EXPECT_NEAR(Position3D("Ball").x, Position3D("Pusher").x + 1.0f, 2.0f * kRest);
        EXPECT_GT(Position3D("Ball").x, 0.5f);
    }

    TEST_F(PhysicsBody3DTest, AWriteOfTheTransformTeleportsTheBodyAndKeepsItsVelocity) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld3D, Ball3D("Ball", 0.0f, 0.0f, 0.0f, {}, R"(<linearVelocity x="1" y="0" z="0"/>)"))));
        Step(8);
        EXPECT_NEAR(Position3D("Ball").x, 8.0f / kStepsPerSecond, kPlace);

        TransformComponent& transform = Require(Node("Ball").FindTransform());
        transform.SetPosition({10.0f, 5.0f, -2.0f});
        Step();

        EXPECT_NEAR(Position3D("Ball").x, 10.0f + 1.0f / kStepsPerSecond, kPlace);
        EXPECT_NEAR(Position3D("Ball").y, 5.0f, kPlace);
        EXPECT_NEAR(Position3D("Ball").z, -2.0f, kPlace);
        EXPECT_NEAR(Component<RigidBodyComponent>("Ball").GetLinearVelocity().x, 1.0f, kPlace);
        EXPECT_NEAR(JoltPosition("Ball").x, Position3D("Ball").x, kPlace);
    }

    TEST_F(PhysicsBody3DTest, ANodeMovedUnderAKinematicParentFollowsIt) {
        constexpr StringView kChild = R"(<node name="Child"><components><component type="TransformComponent" x="2" y="1" z="0"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="SphereColliderComponent" radius="0.5"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld3D,
                                            String(R"(<node name="Parent"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Kinematic"/>
                <component type="BoxColliderComponent"><size x="1" y="1" z="1"/></component></components><children>)") +
                                                String(kChild) + "</children></node>")));
        Step();
        EXPECT_NEAR(JoltPosition("Child").x, 2.0f, kPlace);

        Require(Node("Parent").FindTransform()).SetPosition({5.0f, 0.0f, 3.0f});
        Step();

        EXPECT_NEAR(JoltPosition("Parent").x, 5.0f, kPlace);
        EXPECT_NEAR(JoltPosition("Child").x, 7.0f, kPlace);
        EXPECT_NEAR(JoltPosition("Child").y, 1.0f, kPlace);
        EXPECT_NEAR(JoltPosition("Child").z, 3.0f, kPlace);
    }

    TEST_F(PhysicsBody3DTest, AWriteOfTheTypeTheDampingOrTheSwitchReachesTheLiveBody) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld3D, Ball3D("Ball", 0.0f, 0.0f, 0.0f, {}, R"(<linearVelocity x="1" y="0" z="0"/>)"))));
        Step();
        RigidBodyComponent& body = Component<RigidBodyComponent>("Ball");

        ASSERT_NO_FATAL_FAILURE(Write(body, "linearDamping", PropertyValue(0.5)));
        body.OnPropertyWritten("linearDamping");
        EXPECT_EQ(LinearDampingOf("Ball"), 0.5f);
        EXPECT_NEAR(body.GetLinearVelocity().x, 1.0f, kPlace);

        body.SetEnabled(false);
        EXPECT_FALSE(JoltSystem().GetBodyInterfaceNoLock().IsAdded(BodyRecord("Ball").body));
        const float parked = Position3D("Ball").x;
        Step(8);
        EXPECT_EQ(Position3D("Ball").x, parked);
        body.SetEnabled(true);
        EXPECT_TRUE(JoltSystem().GetBodyInterfaceNoLock().IsAdded(BodyRecord("Ball").body));
        EXPECT_NEAR(body.GetLinearVelocity().x, 1.0f, kPlace);

        ASSERT_NO_FATAL_FAILURE(Write(body, "bodyType", PropertyValue(String("Static"))));
        body.OnPropertyWritten("bodyType");
        EXPECT_EQ(MotionTypeOf("Ball"), JPH::EMotionType::Static);
        const float stopped = Position3D("Ball").x;
        Step(8);
        EXPECT_EQ(Position3D("Ball").x, stopped);

        ASSERT_NO_FATAL_FAILURE(Write(body, "bodyType", PropertyValue(String("Dynamic"))));
        body.OnPropertyWritten("bodyType");
        EXPECT_EQ(MotionTypeOf("Ball"), JPH::EMotionType::Dynamic);
        Step(8);
        EXPECT_GT(Position3D("Ball").x, stopped);
    }

    TEST_F(PhysicsBody3DTest, ARotationFixedOnASpinningBodyStopsItsSpin) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld3D, Ball3D("Ball", 0.0f, 0.0f, 0.0f, {}, R"(<angularVelocity x="0" y="0" z="3"/>)"))));
        Step(8);
        RigidBodyComponent& body = Component<RigidBodyComponent>("Ball");
        ASSERT_GT(body.GetAngularVelocity().z, 1.0f);

        ASSERT_NO_FATAL_FAILURE(Write(body, "fixedRotation", PropertyValue(true)));
        body.OnPropertyWritten("fixedRotation");
        const Quat locked = Require(Node("Ball").FindTransform()).GetRotation();
        Step(8);

        EXPECT_EQ(body.GetAngularVelocity(), Vec3{});
        EXPECT_EQ(Require(Node("Ball").FindTransform()).GetRotation(), locked);
    }

    TEST_F(PhysicsBody3DTest, AStaticBodyTakesAWriteOfEveryFieldAndKeepsTheDampingForLater) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kStillWorld3D, Ball3D("Ball", 0.0f, 0.0f, 0.0f, R"(bodyType="Static")"))));
        Step();
        RigidBodyComponent& body = Component<RigidBodyComponent>("Ball");
        struct Case {
            StringView field;
            PropertyValue value;
        };
        const Case cases[] = {{"linearDamping", PropertyValue(0.5)},  {"angularDamping", PropertyValue(0.25)}, {"gravityScale", PropertyValue(2.0)},
                              {"fixedRotation", PropertyValue(true)}, {"bullet", PropertyValue(true)},         {"sleepAllowed", PropertyValue(false)}};
        for (const Case& test : cases) {
            ASSERT_NO_FATAL_FAILURE(Write(body, test.field, test.value));
            body.OnPropertyWritten(test.field);
        }
        body.SetLinearVelocity({1.0f, 0.0f, 0.0f});
        body.SetAngularVelocity({0.0f, 1.0f, 0.0f});
        // The inspector names no field
        ASSERT_NO_FATAL_FAILURE(Write(body, "linearDamping", PropertyValue(0.75)));
        body.OnPropertyWritten({});
        Step();

        ASSERT_NO_FATAL_FAILURE(Write(body, "bodyType", PropertyValue(String("Dynamic"))));
        body.OnPropertyWritten("bodyType");

        EXPECT_EQ(LinearDampingOf("Ball"), 0.75f);
        const JPH::Body* const jolt = FindJoltBody("Ball");
        ASSERT_NE(jolt, nullptr);
        EXPECT_EQ(jolt->GetMotionProperties()->GetAngularDamping(), 0.25f);
    }

    TEST_F(PhysicsBody3DTest, ARemovedBodyLeavesNoJoltBodyAndABodyWithoutAColliderMakesNone) {
        constexpr StringView kBare = R"(<node name="Bare"><components><component type="TransformComponent"/><component type="RigidBodyComponent"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, kFloor3D, Ball3D("Ball", 0.0f, 3.0f), kBare)));
        Step();
        EXPECT_EQ(JoltSystem().GetNumBodies(), 2u);
        EXPECT_TRUE(HasJoltBody("Ball"));
        EXPECT_FALSE(HasJoltBody("Bare"));

        Node("Ball").RemoveComponent("RigidBodyComponent"_intern);
        EXPECT_EQ(JoltSystem().GetNumBodies(), 1u);
        Step();
        EXPECT_EQ(JoltSystem().GetNumBodies(), 1u);

        Node("Floor").RemoveComponent("BoxColliderComponent"_intern);
        Step();
        EXPECT_EQ(JoltSystem().GetNumBodies(), 0u);
    }

    TEST_F(PhysicsBody3DTest, ASceneWithOnlyA2DWorldStepsNoJoltBody) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor3D, Ball3D("Ball", 0.0f, 3.0f))));
        Step(8);

        EXPECT_FALSE(Physics3D().IsBuilt());
        EXPECT_EQ(Physics3D().GetStepCount(), 0u);
        EXPECT_TRUE(Physics().IsBuilt());
    }

    TEST_F(PhysicsBody3DTest, ABodyWithoutADensityIsNotPulledByGravity) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D,
                                            R"(<node name="Light"><components><component type="TransformComponent" y="5"/><component type="RigidBodyComponent"/>
                <component type="SphereColliderComponent" radius="0.5" density="0"/></components></node>)")));
        Step(kStepsPerSecond);

        EXPECT_EQ(Position3D("Light").y, 5.0f);
        EXPECT_GT(MassOf("Light"), 0.0f);
    }

    TEST_F(PhysicsBody3DTest, ARefusedBodyAndAnUnevenColliderAreReportedOnceEach) {
        constexpr StringView kWarped = R"(<node name="Warped"><components><component type="TransformComponent" y="3" scaleX="1" scaleY="2" scaleZ="1"/><component type="RigidBodyComponent"/>
            <component type="SphereColliderComponent" radius="0.5"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, kWarped)));
        LogRecorder log;

        Step(4);
        LogEvent::Flush();

        EXPECT_FALSE(HasJoltBody("Warped"));
        EXPECT_EQ(log.Count(LogLevel::Error, {"Warped", "not even and positive"}), 1u);

        Insert(
            R"(<node name="Hull"><components><component type="TransformComponent" y="9"/><component type="RigidBodyComponent"/><component type="SphereColliderComponent" radius="0.5"/></components><children>
            <node name="Wing"><components><component type="TransformComponent" scaleX="1" scaleY="3" scaleZ="1"/><component type="BoxColliderComponent"><size x="1" y="1" z="1"/></component></components></node>
            </children></node>)");
        Step(4);
        LogEvent::Flush();
        EXPECT_TRUE(HasJoltBody("Hull"));
        EXPECT_EQ(log.Count(LogLevel::Error, {"Wing", "not even and positive"}), 1u);
        EXPECT_NEAR(MassOf("Hull"), 4.0f / 3.0f * kPi * 0.5f * 0.5f * 0.5f, kRelative);

        Insert(R"(<node name="Mover"><components><component type="TransformComponent" y="9"/><component type="RigidBodyComponent" bodyType="Kinematic"/></components><children>
            <node name="Rider"><components><component type="TransformComponent"/><component type="RigidBodyComponent"/><component type="SphereColliderComponent" radius="0.5"/></components></node>
            </children></node>)");
        Step(4);
        LogEvent::Flush();
        EXPECT_FALSE(HasJoltBody("Rider"));
        EXPECT_EQ(log.Count(LogLevel::Error, {"Rider", "moving parent"}), 1u);
    }

    TEST_F(PhysicsBody3DTest, TwoRunsOfOneSceneGiveEqualBitsWithNoPoolAndWithTwoWorkers) {
        constexpr StringView kPile = R"(<node name="Wall"><components><component type="TransformComponent" x="3" y="1" z="0"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="BoxColliderComponent"><size x="1" y="2" z="6"/></component></components></node>)";
        String nodes = Format("{}{}{}", kWorld3D, kFloor3D, kPile);
        for (int i = 0; i < 6; ++i) {
            const float offset = static_cast<float>(i);
            nodes += Ball3D(Format("Ball{}", i), -2.0f + 0.3f * offset, 2.0f + 1.2f * offset, 0.2f * offset, {}, Format(R"(<linearVelocity x="{}" y="0" z="0"/>)", 0.5f * offset));
            nodes += Crate3D(Format("Crate{}", i), 0.4f * offset, 1.5f + 1.1f * offset, -0.3f * offset, {}, R"(<angularVelocity x="1" y="2" z="3"/>)");
        }

        const auto run = [&](uint32_t threads) {
            Load(nodes);
            Physics3D().SetThreadCount(threads);
            Step(2 * kStepsPerSecond);
            return Bits();
        };
        const String single = run(1);
        ASSERT_FALSE(single.empty());
        // The crates were turned by their spin, so the rotations are in the bits
        EXPECT_NE(Require(Node("Crate5").FindTransform()).GetRotation().w, 1.0f);
#if !BE_SINGLE_THREAD
        const String again = run(1);
        EXPECT_EQ(again, single);
        const String pooled = run(2);
        EXPECT_GT(Physics3D().GetThreadCount(), 1u);
        EXPECT_EQ(pooled, single) << pooled.c_str();
#endif
    }

}  // namespace BECore::Tests
