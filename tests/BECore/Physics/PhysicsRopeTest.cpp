// A RopeComponent in a scene with a 3D world: where it hangs, what moves it, when it is laid anew and what it says it cannot do.

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RopeComponent.h>

namespace BECore::Tests {

    namespace {

        constexpr float kPlaceTolerance = 1.0e-3f;

        /// A node at (@p x, @p y, 0) that pins hold on to
        String Peg(StringView name, float x, float y, StringView transform = {}, StringView children = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" {}>{}</component></components></node>)", name, x, y, transform, children);
        }

        /// A node `Rope` with a rope of the attributes @p attributes, pinned to the nodes @p start and @p end; an empty name leaves an end free
        String Rope(StringView start, StringView end, StringView attributes = {}) {
            return Format(R"(<node name="Rope"><components><component type="RopeComponent" {}><start node="{}"/><end node="{}"/></component></components></node>)", attributes, start, end);
        }

        float Distance(const Vec3& first, const Vec3& second) {
            const Vec3 delta{first.x - second.x, first.y - second.y, first.z - second.z};
            return std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
        }

        class PhysicsRopeTest : public PhysicsScene3DTest {
        protected:
            RopeComponent& TheRope() const {
                return Component<RopeComponent>("Rope");
            }

            Span<const Vec3> Particles() const {
                return TheRope().GetParticles();
            }

            void MoveTo(StringView node, const Vec3& position) {
                Require(Node(node).FindTransform()).SetPosition(position);
            }

            static void ExpectAt(const Vec3& particle, const Vec3& place) {
                EXPECT_LT(Distance(particle, place), kPlaceTolerance) << "(" << particle.x << ", " << particle.y << ", " << particle.z << ")";
            }
        };

    }  // namespace

    TEST_F(PhysicsRopeTest, ARopeHangsBetweenTwoNodesAndFollowsOneThatMoves) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, Peg("Left", 0, 2), Peg("Right", 1, 2), Rope("Left", "Right", R"(length="2")"))));
        Step(2 * kStepsPerSecond);

        ASSERT_EQ(Particles().size(), 17u);
        ExpectAt(Particles().front(), {0, 2, 0});
        ExpectAt(Particles().back(), {1, 2, 0});
        EXPECT_LT(Particles()[8].y, 1.3f) << "twice as long as the pins are apart, it hangs far below them";

        MoveTo("Right", {0.8f, 2.5f, 0.3f});
        Step();
        ExpectAt(Particles().back(), {0.8f, 2.5f, 0.3f});
        ExpectAt(Particles().front(), {0, 2, 0});
    }

    TEST_F(PhysicsRopeTest, APinHoldsAPointOfItsNodeInItsSpaceAndAClampedEndLeavesAlongItsTurn) {
        // A quarter turn about Z: the node's X is the scene's Y, and its -Y, along which a clamped end leaves, the scene's X
        const String turned = Peg("Hook", 1, 1, R"(scaleX="2" scaleY="2" scaleZ="2")", R"(<rotation x="0" y="0" z="0.70710678" w="0.70710678"/>)");
        constexpr StringView kRope = R"(<node name="Rope"><components><component type="RopeComponent" length="1.6">
            <start node="Hook" clamp="true"><offset x="0.5"/></start></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, turned, kRope)));
        Step(kStepsPerSecond);

        ASSERT_EQ(Particles().size(), 17u);
        ExpectAt(Particles()[0], {1, 2, 0});
        ExpectAt(Particles()[1], {1.1f, 2, 0});
    }

    TEST_F(PhysicsRopeTest, AFreeEndHangsUnderThePinnedOneAndARopeOfTwoFreeEndsUnderItsNode) {
        constexpr StringView kHung = R"(<node name="Loose"><components><component type="TransformComponent" x="5" y="3"/><component type="RopeComponent" length="0.5"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, Peg("Hook", 0, 2), Rope("", "Hook", R"(length="1")"), kHung)));
        Step();

        ASSERT_EQ(Particles().size(), 17u);
        ExpectAt(Particles().front(), {0, 1, 0});
        ExpectAt(Particles().back(), {0, 2, 0});
        const Span<const Vec3> loose = Component<RopeComponent>("Loose").GetParticles();
        ASSERT_EQ(loose.size(), 17u);
        EXPECT_NEAR(loose.front().x, 5.0f, kPlaceTolerance);
        EXPECT_NEAR(loose.front().y - loose.back().y, 0.5f, kPlaceTolerance) << "with nothing to hold it, it falls as it was laid";
    }

    TEST_F(PhysicsRopeTest, APinThatJumpsFartherThanTheRopeAndAChangeOfItsSegmentsLayItAnew) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Peg("Hook", 0, 2), Rope("Hook", "", R"(length="1")"))));
        Step(kStepsPerSecond);

        MoveTo("Hook", {20, 2, 0});
        Step();
        // Whipped instead, the free end would still be far behind
        ExpectAt(Particles().front(), {20, 2, 0});
        ExpectAt(Particles().back(), {20, 1, 0});

        TheRope().SetSegments(4);
        Step();
        EXPECT_EQ(Particles().size(), 5u);
    }

    TEST_F(PhysicsRopeTest, ARopeGoesWithItsComponentItsSwitchAndItsWorldAndIsLaidAnew) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Peg("Hook", 0, 2), Rope("Hook", "", R"(length="1")"))));
        Step();
        ASSERT_FALSE(Particles().empty());

        TheRope().SetEnabled(false);
        EXPECT_TRUE(Particles().empty());
        Step();
        EXPECT_TRUE(Particles().empty()) << "a disabled rope is not stepped";
        TheRope().SetEnabled(true);
        Step();
        ASSERT_EQ(Particles().size(), 17u);

        Node("World3D").RemoveComponent("PhysicsWorld3DComponent"_intern);
        EXPECT_TRUE(Particles().empty());
        Node("World3D").AddComponent(BECore::New<PhysicsWorld3DComponent>());
        Step();
        ASSERT_EQ(Particles().size(), 17u);
        ExpectAt(Particles().front(), {0, 2, 0});

        Node("Rope").RemoveComponent("RopeComponent"_intern);
        Step();
        const IntrusivePtr<RopeComponent> again = BECore::New<RopeComponent>();
        RopePin pin;
        pin.node = "Hook";
        again->SetStart(pin);
        again->SetLength(0.5f);
        Node("Rope").AddComponent(again);
        Step();
        ASSERT_EQ(again->GetParticles().size(), 17u);
        ExpectAt(again->GetParticles().back(), {0, 1.5f, 0});
    }

    TEST_F(PhysicsRopeTest, APinThatLosesItsNodeHoldsItsEndWhereItWasAndIsLoggedOnce) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, Peg("Left", 0, 2), Peg("Right", 1, 2), Rope("Left", "Right"))));
        Step();
        LogRecorder log;

        Main().GetRootNode().RemoveChild(&Node("Right"));
        Step(kStepsPerSecond);
        LogEvent::Flush();

        ExpectAt(Particles().back(), {1, 2, 0});
        EXPECT_EQ(log.Count(LogLevel::Error, {"'end.node' names no node"}), 1u);
    }

    TEST_F(PhysicsRopeTest, WhatARopeCannotLayOrTakeIsLoggedOncePerWriteAndFound) {
        constexpr StringView kRopes = R"(<node name="Lost"><components><component type="RopeComponent"><start node="Nowhere"/></component></components></node>
            <node name="Rope"><components><component type="RopeComponent" segments="1000" stiffness="5" length="1"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, kRopes)));

        const ContentFindings findings = Validate();
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Lost", "start", "names no node"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Lost", "length", "no length"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Rope", "segments", "1000"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Rope", "stiffness", "5"), 1u);

        LogRecorder log;
        Step(3);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"'Lost'", "names no node"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"'stiffness'"}), 1u);
        EXPECT_TRUE(Component<RopeComponent>("Lost").GetParticles().empty());
        EXPECT_EQ(Particles().size(), 129u) << "clamped to what a rope takes";

        TheRope().SetStiffness(7.0f);
        Step(3);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"'stiffness'"}), 2u);
    }

    TEST_F(PhysicsRopeTest, ASceneSimulatedIn2DHasNoRopeAndSaysSoOnce) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, Rope("", "", R"(length="1")"))));
        LogRecorder log;
        Step(3);
        LogEvent::Flush();

        EXPECT_TRUE(Particles().empty());
        EXPECT_EQ(log.Count(LogLevel::Error, {"simulated in 2D", "rope"}), 1u);
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "Rope", "", "simulated in 2D"), 1u);
    }

}  // namespace BECore::Tests
