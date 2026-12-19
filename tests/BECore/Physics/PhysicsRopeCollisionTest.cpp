// What the rope of a 3D scene lies on and what it passes through.

#include <BECore/Physics/PhysicsRopeTestSupport.h>
#include <Physics/Components/SphereColliderComponent.h>

namespace BECore::Tests {

    namespace {

        constexpr float kRadius = 0.02f;
        constexpr float kTolerance = 3.0e-3f;

        /// A body of the type @p type at (@p x, @p y, 0) with the one collider @p collider
        String BodyNode(StringView name, float x, float y, StringView type, StringView collider, StringView body = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RigidBodyComponent" bodyType="{}" {}/>{}</components></node>)", name, x,
                          y, type, body, collider);
        }

        String Box(float x, float y, float z, StringView attributes = {}) {
            return Format(R"(<component type="BoxColliderComponent" {}><size x="{}" y="{}" z="{}"/></component>)", attributes, x, y, z);
        }

        class PhysicsRopeCollisionTest : public PhysicsModelScene3DTest {
        protected:
            Span<const Vec3> Particles() const {
                return Component<RopeComponent>("Rope").GetParticles();
            }

            /// Carries the nodes `Left` and `Right` from where they stand to (-@p x, @p y) and (@p x, @p y) in a second. A test lays its rope
            /// straight above an obstacle and lowers it: laid through one, it would stay on the side it was laid
            void Lower(float x, float y) {
                const Vec3 left = Require(Node("Left").FindTransform()).GetPosition();
                const Vec3 right = Require(Node("Right").FindTransform()).GetPosition();
                for (int i = 1; i <= kStepsPerSecond; ++i) {
                    const float share = static_cast<float>(i) / kStepsPerSecond;
                    Require(Node("Left").FindTransform()).SetPosition(Vec3{left.x + (-x - left.x) * share, left.y + (y - left.y) * share, 0});
                    Require(Node("Right").FindTransform()).SetPosition(Vec3{right.x + (x - right.x) * share, right.y + (y - right.y) * share, 0});
                    Step();
                }
            }

            /// How deep the deepest particle stands in the box of the half extents @p half about @p centre, its radius counted
            float DepthInBox(const Vec3& centre, const Vec3& half) const {
                float deepest = 0.0f;
                for (const Vec3& particle : Particles()) {
                    const float x = std::abs(particle.x - centre.x) - half.x;
                    const float y = std::abs(particle.y - centre.y) - half.y;
                    const float z = std::abs(particle.z - centre.z) - half.z;
                    const float inside = eastl::max(x, eastl::max(y, z));
                    const float outside = std::sqrt(eastl::max(x, 0.0f) * eastl::max(x, 0.0f) + eastl::max(y, 0.0f) * eastl::max(y, 0.0f) + eastl::max(z, 0.0f) * eastl::max(z, 0.0f));
                    deepest = eastl::max(deepest, kRadius - (inside > 0.0f ? outside : inside));
                }
                return deepest;
            }

            /// How far off the vertical line under its pin the rope goes
            float Deflection() const {
                float most = 0.0f;
                for (const Vec3& particle : Particles()) {
                    most = eastl::max(most, eastl::max(std::abs(particle.x), std::abs(particle.z)));
                }
                return most;
            }

            float Lowest() const {
                float lowest = Particles().front().y;
                for (const Vec3& particle : Particles()) {
                    lowest = eastl::min(lowest, particle.y);
                }
                return lowest;
            }
        };

    }  // namespace

    TEST_F(PhysicsRopeCollisionTest, ARopeRestsOnAStaticBox) {
        const String table = BodyNode("Table", 0, 0.5f, "Static", Box(1, 0.4f, 1));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld3D, table, Peg("Left", -1.5f, 1.2f), Peg("Right", 1.5f, 1.2f), Rope("Left", "Right", R"(length="3")"))));
        Step();
        Lower(1, 1);
        Step(2 * kStepsPerSecond);

        EXPECT_LT(DepthInBox({0, 0.5f, 0}, {0.5f, 0.2f, 0.5f}), kTolerance);
        EXPECT_NEAR(Particles()[8].y, 0.7f + kRadius, kTolerance) << "its middle lies on the top";
    }

    TEST_F(PhysicsRopeCollisionTest, ARopeLiesOverACapsule) {
        const String beam = BodyNode("Beam", 0, 0, "Static", R"(<component type="CapsuleColliderComponent" radius="0.25" height="2" axis="Z"/>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld3D, beam, Peg("Left", -0.9f, 0.5f), Peg("Right", 0.9f, 0.5f), Rope("Left", "Right", R"(length="1.8" segments="24")"))));
        Step();
        Lower(0.6f, 0.4f);
        Step(2 * kStepsPerSecond);

        for (const Vec3& particle : Particles()) {
            EXPECT_GT(std::sqrt(particle.x * particle.x + particle.y * particle.y), 0.25f + kRadius - kTolerance) << particle.x << " " << particle.y;
        }
        // Wider: the chord of a segment stands off the round of the capsule, which holds the middle of the segment out
        EXPECT_NEAR(Particles()[12].y, 0.25f + kRadius, 2 * kTolerance);
    }

    TEST_F(PhysicsRopeCollisionTest, ARopeLiesOnAMeshFloorAndStaysPut) {
        const String floor = BodyNode("Ground", 0, 0, "Static", Format(R"(<component type="MeshColliderComponent" model="{}"/>)", ModelFile("floor.glb")));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld3D, floor, Peg("Left", -1, 1), Peg("Right", 1, 1), Rope("Left", "Right", R"(length="2" segments="32")"))));
        Step();
        Lower(0.5f, 0.4f);
        Step(3 * kStepsPerSecond);

        EXPECT_GT(Lowest(), kRadius - kTolerance);
        EXPECT_NEAR(Particles()[16].y, kRadius, kTolerance) << "its slack lies on the floor";
        const Vec3 middle = Particles()[16];
        Step(kStepsPerSecond);
        EXPECT_LT(Distance(Particles()[16], middle), 0.01f) << "the edges between the triangles push nothing along the floor";
    }

    TEST_F(PhysicsRopeCollisionTest, ARopeThatStartsInsideABoxComesOutWithoutBeingThrown) {
        // Both pins inside, so the whole rope is laid inside; the top, 0.2 above them, is the nearest way out
        const String block = BodyNode("Block", 0, -1, "Static", Box(3, 3, 3));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld3D, block, Peg("Left", -0.3f, 0.3f), Peg("Right", 0.3f, 0.3f), Rope("Left", "Right", R"(length="1.4")"))));
        float highest = 0.0f;
        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            Step();
            for (const Vec3& particle : Particles()) {
                highest = eastl::max(highest, particle.y);
            }
        }

        for (size_t i = 1; i + 1 < Particles().size(); ++i) {
            EXPECT_GT(Particles()[i].y, 0.5f + kRadius - kTolerance) << i;
        }
        EXPECT_LT(highest, 1.0f) << "what was pushed out of the box took no speed from it";
    }

    TEST_F(PhysicsRopeCollisionTest, AMovingKinematicBodyPushesARope) {
        const String paddle = BodyNode("Paddle", -1, 1.3f, "Kinematic", R"(<component type="SphereColliderComponent" radius="0.2"/>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, paddle, Peg("Hook", 0, 2), Rope("Hook", "", R"(length="1")"))));
        Step(kStepsPerSecond);
        ASSERT_LT(Deflection(), 0.001f);

        float x = -1.0f;
        for (int i = 0; i < kStepsPerSecond; ++i) {
            x = eastl::min(x + 0.02f, 0.1f);
            Require(Node("Paddle").FindTransform()).SetPosition(Vec3{x, 1.3f, 0});
            Step();
        }

        for (const Vec3& particle : Particles()) {
            EXPECT_GT(Distance(particle, {x, 1.3f, 0}), 0.2f + kRadius - kTolerance);
        }
        EXPECT_GT(Deflection(), 0.2f) << "it was carried to the far side of the paddle";
    }

    TEST_F(PhysicsRopeCollisionTest, ARopePassesThroughWhatIsNoObstacleToIt) {
        // Each stands where a rope hanging from the hook would be bent by it
        const String ball = R"(<component type="SphereColliderComponent" radius="0.2"/>)";
        const String sensor = R"(<component type="SphereColliderComponent" radius="0.2" sensor="true"/>)";
        const String off = R"(<component type="SphereColliderComponent" radius="0.2"/>)";
        const String gone = R"(<component type="SphereColliderComponent" radius="0.2"/>)";
        const String other = R"(<component type="SphereColliderComponent" radius="0.2" collisionLayer="Ghost"/>)";
        const String scene = Format("{}{}{}{}{}{}{}{}", kWorld3D, BodyNode("Loose", 0.1f, 1.7f, "Dynamic", ball, R"(gravityScale="0")"), BodyNode("Sensor", 0.1f, 1.4f, "Static", sensor),
                                    BodyNode("Off", 0.1f, 1.1f, "Static", off), BodyNode("Gone", 0.1f, 0.8f, "Static", gone), BodyNode("Ghost", 0.1f, 0.5f, "Static", other), Peg("Hook", 0, 2),
                                    Rope("Hook", "", R"(length="1.8")"));
        ASSERT_NO_FATAL_FAILURE(Load(scene));
        const IntrusivePtr<RopeComponent> rope = IntrusivePtr<RopeComponent>(&Component<RopeComponent>("Rope"));
        rope->SetCollidesWith({"Default"_intern});
        Component<SphereColliderComponent>("Off").SetEnabled(false);
        Node("Gone").RemoveComponent("SphereColliderComponent"_intern);
        Step(2 * kStepsPerSecond);

        EXPECT_LT(Deflection(), 0.001f);
        EXPECT_NEAR(Require(Node("Loose").FindTransform()).GetPosition().x, 0.1f, 1.0e-4f) << "a rope moves no body";

        // The layer it did not name, once it names none
        rope->SetCollidesWith({});
        Step(kStepsPerSecond);
        EXPECT_GT(Deflection(), 0.05f);
    }

    TEST_F(PhysicsRopeCollisionTest, FrictionHoldsARopeOnASlope) {
        // A plank turned 20 degrees about Z, whose slope is tan 20 = 0.36
        constexpr StringView kPlank = R"(<node name="Plank"><components><component type="TransformComponent"><rotation x="0" y="0" z="0.17364818" w="0.98480775"/></component>
            <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent" friction="0"><size x="8" y="0.2" z="1"/></component></components></node>)";
        const auto slide = [&](float friction) {
            Load(Format("{}{}<node name=\"Rope\"><components><component type=\"TransformComponent\" y=\"0.5\"/>"
                        "<component type=\"RopeComponent\" length=\"0.3\" friction=\"{}\"/></components></node>",
                        kWorld3D, kPlank, friction));
            Step(2 * kStepsPerSecond);
            const Vec3 at = Particles().front();
            Step(kStepsPerSecond);
            return Distance(at, Particles().front());
        };

        EXPECT_GT(slide(0.0f), 0.5f);
        EXPECT_LT(slide(1.0f), 0.01f);
    }

}  // namespace BECore::Tests
