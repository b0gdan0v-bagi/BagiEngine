// The character of a 3D world: how it walks, climbs, falls and jumps, what keeps a node from being one, what takes it out of the world, and that its steps are the same
// with any number of threads

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/CharacterControllerComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Jolt/JoltRuntime.h>

namespace BECore::Tests {

    namespace {

        constexpr float kNear = 0.05f;
        /// The capsule of HeroNode() stands with its position this high over what it stands on
        constexpr float kHalfHeight = 0.9f;
        constexpr StringView kCapsule = R"(<component type="CapsuleColliderComponent" radius="0.3" height="1.8"/>)";

        /// A character named Hero at (@p x, @p y, 0) with the attributes @p character of its controller and the components @p shape
        String HeroNode(float x = 0.0f, float y = kHalfHeight, StringView character = {}, StringView shape = kCapsule) {
            return Format(R"(<node name="Hero"><components><component type="TransformComponent" x="{}" y="{}"/><component type="CharacterControllerComponent" {}/>{}</components></node>)", x, y,
                          character, shape);
        }

        /// A static box of @p width by @p height by 8 metres about (@p x, @p y, 0)
        String Slab(StringView name, float x, float y, float width, float height, StringView transform = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}">{}</component><component type="RigidBodyComponent" bodyType="Static"/>
                <component type="BoxColliderComponent"><size x="{}" y="{}" z="8"/></component></components></node>)",
                          name, x, y, transform, width, height);
        }

        /// A ramp whose face starts at x = 1 on the floor and rises at @p degrees, 8 metres long and 1 thick
        String Ramp(float degrees) {
            const float radians = degrees * 3.14159265f / 180.0f;
            const float cosine = std::cos(radians);
            const float sine = std::sin(radians);
            // The middle of the box lies half its length along the face from its lower end, and half its thickness below the face
            const float x = 1.0f + 4.0f * cosine + 0.5f * sine;
            const float y = 4.0f * sine - 0.5f * cosine;
            return Slab("Ramp", x, y, 8.0f, 1.0f, Format(R"(<rotation x="0" y="0" z="{}" w="{}"/>)", std::sin(0.5f * radians), std::cos(0.5f * radians)));
        }

        class PhysicsCharacter3DTest : public PhysicsModelScene3DTest {
        protected:
            void LoadOnFloor(StringView nodes) {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), nodes)));
            }

            CharacterControllerComponent& Hero() const {
                return Component<CharacterControllerComponent>("Hero");
            }

            Vec3 At() const {
                return Require(Node("Hero").FindTransform()).GetPosition();
            }

            void Put(const Vec3& position) const {
                Require(Node("Hero").FindTransform()).SetPosition(position);
            }

            /// Walks at @p speed along X for @p seconds
            void Walk(float speed, float seconds) {
                Hero().SetMoveVelocity({speed, 0.0f, 0.0f});
                Step(static_cast<int>(seconds * kStepsPerSecond));
            }
        };

    }  // namespace

    TEST_F(PhysicsCharacter3DTest, FallsLandsAndTellsWhatItStandsOn) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(HeroNode(0.0f, 3.0f)));
        Step(5);
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::InAir);
        EXPECT_EQ(Hero().GetGroundNode(), nullptr);
        EXPECT_LT(At().y, 3.0f);
        EXPECT_LT(Hero().GetVelocity().y, -0.5f);

        Step(2 * kStepsPerSecond);

        EXPECT_NEAR(At().y, kHalfHeight, kNear);
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::OnGround);
        EXPECT_EQ(Hero().GetGroundNode(), &Node("Floor"));
        EXPECT_NEAR(Hero().GetGroundNormal().y, 1.0f, kNear);
        EXPECT_NEAR(Hero().GetVelocity().y, 0.0f, kNear);
    }

    TEST_F(PhysicsCharacter3DTest, OneThatIsPutOnTheFloorStandsFromTheFirstStep) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(HeroNode()));
        Step();
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::OnGround);
        EXPECT_NEAR(At().y, kHalfHeight, kNear);
    }

    TEST_F(PhysicsCharacter3DTest, WalksAtItsMoveVelocityAndStopsAtAWall) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(), Slab("Wall", 4.0f, 2.0f, 1.0f, 4.0f))));
        Hero().SetMoveVelocity({2.0f, 7.0f, 0.0f});
        Step(kStepsPerSecond);
        EXPECT_NEAR(At().x, 2.0f, 0.1f);
        EXPECT_NEAR(At().y, kHalfHeight, kNear);
        EXPECT_NEAR(Hero().GetVelocity().x, 2.0f, 0.1f);

        Step(2 * kStepsPerSecond);

        // The face of the wall is at 3.5 and the capsule is 0.3 thick
        EXPECT_NEAR(At().x, 3.2f, kNear);
        EXPECT_NEAR(Hero().GetVelocity().x, 0.0f, kNear);
    }

    TEST_F(PhysicsCharacter3DTest, ClimbsASlopeUpToMaxSlopeAndNoSteeperOne) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(), Ramp(30.0f))));
        Walk(2.0f, 2.0f);
        EXPECT_GT(At().x, 3.0f);
        EXPECT_GT(At().y, kHalfHeight + 1.0f);
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::OnGround);
        EXPECT_EQ(Hero().GetGroundNode(), &Node("Ramp"));

        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(), Ramp(65.0f))));
        Walk(2.0f, 2.0f);
        EXPECT_LT(At().x, 2.0f);
        EXPECT_LT(At().y, kHalfHeight + 0.3f);

        // The same slope with a higher limit is a way up
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(0.0f, kHalfHeight, R"(maxSlope="70")"), Ramp(65.0f))));
        Walk(2.0f, 2.0f);
        EXPECT_GT(At().y, kHalfHeight + 1.0f);
    }

    TEST_F(PhysicsCharacter3DTest, WalksUpAStepUpToStepHeightAndNoHigherOne) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(), Slab("Step", 4.0f, 0.15f, 5.0f, 0.3f))));
        Walk(2.0f, 1.5f);
        EXPECT_GT(At().x, 2.0f);
        EXPECT_NEAR(At().y, kHalfHeight + 0.3f, kNear);

        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(), Slab("Step", 4.0f, 0.35f, 5.0f, 0.7f))));
        Walk(2.0f, 1.5f);
        EXPECT_LT(At().x, 1.5f);
        EXPECT_NEAR(At().y, kHalfHeight, kNear);

        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(0.0f, kHalfHeight, R"(stepHeight="0.8")"), Slab("Step", 4.0f, 0.35f, 5.0f, 0.7f))));
        Walk(2.0f, 1.5f);
        EXPECT_NEAR(At().y, kHalfHeight + 0.7f, kNear);
    }

    TEST_F(PhysicsCharacter3DTest, SticksToTheFloorGoingDownStairs) {
        const String stairs = Format("{}{}{}", Slab("Top", -1.0f, 0.45f, 3.0f, 0.9f), Slab("Middle", 1.0f, 0.3f, 1.0f, 0.6f), Slab("Low", 2.0f, 0.15f, 1.0f, 0.3f));
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(-1.0f, kHalfHeight + 0.9f), stairs)));
        Step();
        Hero().SetMoveVelocity({2.0f, 0.0f, 0.0f});
        for (int step = 0; step < 2 * kStepsPerSecond; ++step) {
            Step();
            // Over an edge the round end of the capsule may lean on it as on a steep slope, but it never comes off
            ASSERT_NE(Hero().GetGroundState(), CharacterGroundState::InAir) << "at x = " << At().x;
        }
        EXPECT_NEAR(At().y, kHalfHeight, kNear);
    }

    TEST_F(PhysicsCharacter3DTest, JumpsOnlyFromTheGround) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(HeroNode()));
        Step();
        Hero().Jump(5.0f);
        Step();
        EXPECT_GT(Hero().GetVelocity().y, 4.0f);
        float highest = At().y;
        for (int step = 0; step < 2 * kStepsPerSecond; ++step) {
            // In the air from the second step on: no jump comes of it
            if (step == 10) {
                Hero().Jump(5.0f);
            }
            Step();
            highest = eastl::max(highest, At().y);
        }
        // 5 m/s against 9.81 m/s^2 rises 1.27 m
        EXPECT_NEAR(highest, kHalfHeight + 1.27f, 0.1f);
        EXPECT_NEAR(At().y, kHalfHeight, kNear);
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::OnGround);
    }

    TEST_F(PhysicsCharacter3DTest, ACeilingEndsAJumpAtOnce) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(), Slab("Ceiling", 0.0f, 2.5f, 4.0f, 1.0f))));
        Step();
        Hero().Jump(8.0f);
        Step(kStepsPerSecond / 4);
        EXPECT_NEAR(At().y, kHalfHeight, kNear);
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::OnGround);
    }

    TEST_F(PhysicsCharacter3DTest, RidesAKinematicPlatform) {
        constexpr StringView kLift = R"(<node name="Lift"><components><component type="TransformComponent" y="1"/><component type="RigidBodyComponent" bodyType="Kinematic">
            <linearVelocity x="1" y="0.5" z="0"/></component><component type="BoxColliderComponent"><size x="3" y="0.2" z="3"/></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", kLift, HeroNode(0.0f, 1.1f + kHalfHeight))));
        Step(2 * kStepsPerSecond);
        EXPECT_NEAR(At().x, 2.0f, 0.1f);
        EXPECT_NEAR(At().y, 1.1f + 1.0f + kHalfHeight, 0.1f);
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::OnGround);
        EXPECT_EQ(Hero().GetGroundNode(), &Node("Lift"));
    }

    TEST_F(PhysicsCharacter3DTest, AWriteOfTheTransformTeleportsAndAParentCarries) {
        const String carrier = Format(R"(<node name="Carrier"><components><component type="TransformComponent"/></components><children>{}</children></node>)", HeroNode());
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(carrier));
        Step(2);
        Put({5.0f, 4.0f, 0.0f});
        Step();
        EXPECT_NEAR(At().x, 5.0f, kNear);
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::InAir);
        Step(2 * kStepsPerSecond);
        EXPECT_NEAR(At().y, kHalfHeight, kNear);

        Require(Node("Carrier").FindTransform()).SetPosition({2.0f, 0.0f, 0.0f});
        Step(2);
        // The position of the node is its own, so the character stays at it under the new place of the parent
        EXPECT_NEAR(At().x, 5.0f, kNear);
        Walk(1.0f, 1.0f);
        EXPECT_NEAR(At().x, 6.0f, 0.1f);
    }

    TEST_F(PhysicsCharacter3DTest, GravityScaleWeighsItsFall) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(HeroNode(0.0f, 5.0f, R"(gravityScale="0")")));
        Step(kStepsPerSecond);
        EXPECT_NEAR(At().y, 5.0f, kNear);
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::InAir);
    }

    TEST_F(PhysicsCharacter3DTest, MeetsOnlyWhatItsLayerAndMaskLetItAndWhoseMaskLetsIt) {
        const auto fallsThrough = [this](StringView heroMask, StringView floorMask) {
            const auto mask = [](StringView layer) { return layer.empty() ? String() : Format(R"(<collisionMask><item value="{}"/></collisionMask>)", layer); };
            const String floor = Format(R"(<node name="Floor"><components><component type="TransformComponent" y="-0.5"/><component type="RigidBodyComponent" bodyType="Static"/>
                <component type="BoxColliderComponent" collisionLayer="Ground"><size x="20" y="1" z="20"/>{}</component></components></node>)",
                                        mask(floorMask));
            const String shape = Format(R"(<component type="CapsuleColliderComponent" radius="0.3" height="1.8" collisionLayer="Hero">{}</component>)", mask(heroMask));
            Load(Format("{}{}{}", kWorld3D, floor, HeroNode(0.0f, kHalfHeight, {}, shape)));
            Step(kStepsPerSecond);
            return At().y < 0.0f;
        };
        EXPECT_FALSE(fallsThrough("Ground", "Hero"));
        EXPECT_TRUE(fallsThrough("Walls", {}));
        EXPECT_TRUE(fallsThrough({}, "Walls"));
    }

    TEST_F(PhysicsCharacter3DTest, TakesItsShapeFromTheColliderOfItsNodeWithItsOffsetAndScale) {
        constexpr StringView kRaised = R"(<component type="BoxColliderComponent"><size x="0.5" y="1" z="0.5"/><offset x="0" y="1" z="0"/></component>)";
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(HeroNode(0.0f, 1.0f, {}, kRaised)));
        Step(kStepsPerSecond);
        // The box reaches from 0.5 to 1.5 over the node
        EXPECT_NEAR(At().y, -0.5f, kNear);

        Require(Node("Hero").FindTransform()).SetScale({2.0f, 2.0f, 2.0f});
        Put({0.0f, 1.0f, 0.0f});
        Step(kStepsPerSecond);
        EXPECT_NEAR(At().y, -1.0f, kNear);
    }

    TEST_F(PhysicsCharacter3DTest, AHullIsAShapeOfACharacter) {
        const String gem = Format(R"(<component type="ConvexHullColliderComponent" model="{}"/>)", ModelFile("gem.glb"));
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(HeroNode(0.0f, 2.0f, {}, gem)));
        Step(2 * kStepsPerSecond);
        EXPECT_NEAR(At().y, 0.5f, kNear);
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::OnGround);
    }

    TEST_F(PhysicsCharacter3DTest, WhatKeepsANodeFromBeingACharacterIsLoggedOnceAndFound) {
        const auto node = [](StringView name, StringView components) { return Format(R"(<node name="{}"><components>{}</components></node>)", name, components); };
        constexpr StringView kPlace = R"(<component type="TransformComponent" y="5"/>)";
        constexpr StringView kController = R"(<component type="CharacterControllerComponent"/>)";
        const String naked = node("Naked", Format("{}{}", kController, kCapsule));
        const String bodied = node("Bodied", Format(R"({}{}<component type="RigidBodyComponent"/>{})", kPlace, kController, kCapsule));
        const String hollow = node("Hollow", Format(R"({}{}<component type="SphereColliderComponent" radius="0.5" sensor="true"/>)", kPlace, kController));
        const String meshed = node("Meshed", Format(R"({}{}<component type="MeshColliderComponent" model="{}"/>)", kPlace, kController, ModelFile("floor.glb")));
        const String squashed = node("Squashed", Format(R"(<component type="TransformComponent" scaleY="2"/>{}{})", kController, kCapsule));
        const String mover = Format(R"(<node name="Mover"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Kinematic"/></components>
            <children>{}</children></node>)",
                                    node("Rider", Format("{}{}{}", kPlace, kController, kCapsule)));
        LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}{}{}{}{}", naked, bodied, hollow, meshed, squashed, mover)));
        Step(3);
        LogEvent::Flush();

        const ContentFindings findings = Validate();

        const std::initializer_list<Pair<StringView, StringView>> refused{
            {"Naked", "no TransformComponent"},       {"Bodied", "a RigidBodyComponent too"},          {"Hollow", "no collider that is no sensor"},
            {"Meshed", "a mesh cannot be the shape"}, {"Squashed", "a scale of the node or above it"}, {"Mover/Rider", "a body that is not static"}};
        for (const auto& [name, reason] : refused) {
            const String found(name);
            EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, name, "", reason), 1u) << found.c_str();
            const StringView leaf = name == "Mover/Rider" ? StringView("Rider") : name;
            const String quoted = Format("{}': ", leaf);
            EXPECT_EQ(log.Count(LogLevel::Error, {"no character for the node", quoted, reason}), 1u) << found.c_str();
        }
        EXPECT_EQ(Component<CharacterControllerComponent>("Bodied").GetGroundState(), CharacterGroundState::InAir);
        // The body of the node that holds one takes the collider, so it falls as any ball would
        EXPECT_LT(Require(Node("Bodied").FindTransform()).GetPosition().y, 5.0f);
    }

    TEST_F(PhysicsCharacter3DTest, A2DSceneHasNoCharacter) {
        LogRecorder log;
        constexpr StringView kFlat = R"(<node name="World2D"><components><component type="PhysicsWorld2DComponent"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kFlat, HeroNode(0.0f, 3.0f))));
        Step(3);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"no character for the node", "simulated in 2D"}), 1u);
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "Hero", "", "simulated in 2D"), 1u);
        EXPECT_EQ(At().y, 3.0f);
    }

    TEST_F(PhysicsCharacter3DTest, OtherCollidersOfTheNodeAndBelowItTakeNoPartAndSaySo) {
        const String extras = Format(R"({}<component type="SphereColliderComponent" radius="2" sensor="true"/><component type="BoxColliderComponent"><size x="6" y="6" z="6"/></component>)", kCapsule);
        const String hero = Format(R"(<node name="Hero"><components><component type="TransformComponent" y="{}"/><component type="CharacterControllerComponent"/>{}</components>
            <children><node name="Hat"><components><component type="TransformComponent"/><component type="SphereColliderComponent" radius="3"/></components></node></children></node>)",
                                   kHalfHeight, extras);
        // Below a static body, which none of them may join
        const String ground = Format(R"(<node name="Ground"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Static"/></components>
            <children>{}</children></node>)",
                                     hero);
        LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(ground));
        Step(kStepsPerSecond);
        LogEvent::Flush();

        const ContentFindings findings = Validate();

        EXPECT_NEAR(At().y, kHalfHeight, kNear);
        EXPECT_EQ(Hero().GetGroundNode(), &Node("Floor"));
        EXPECT_EQ(JoltSystem().GetNumBodies(), 1u);  // the floor: the ground node has no shape
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Ground/Hero", "", "takes no part"), 2u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Ground/Hero/Hat", "", "takes no part"), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"takes no part", "the character of its node"}), 3u);
    }

    TEST_F(PhysicsCharacter3DTest, LeavesTheWorldWithItsComponentOrColliderAndComesBack) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(HeroNode(0.0f, 3.0f)));
        Step(5);
        float height = At().y;
        const auto stays = [&](StringView what) {
            Step(5);
            EXPECT_EQ(At().y, height) << String(what).c_str();
            EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::InAir);
            EXPECT_EQ(Hero().GetVelocity(), Vec3{});
        };
        const auto falls = [&](StringView what) {
            Step(5);
            EXPECT_LT(At().y, height) << String(what).c_str();
            height = At().y;
        };

        Hero().SetEnabled(false);
        stays("a disabled controller");
        Hero().SetEnabled(true);
        falls("an enabled controller");

        Component<CapsuleColliderComponent>("Hero").SetEnabled(false);
        stays("a disabled collider");
        Component<CapsuleColliderComponent>("Hero").SetEnabled(true);
        falls("an enabled collider");

        Node("Hero").RemoveComponent("CapsuleColliderComponent"_intern);
        stays("no collider");
        IntrusivePtr<CapsuleColliderComponent> capsule = New<CapsuleColliderComponent>();
        capsule->SetRadius(0.3f);
        capsule->SetHeight(1.8f);
        Node("Hero").AddComponent(capsule);
        falls("another collider");

        Node("Hero").RemoveComponent("CharacterControllerComponent"_intern);
        height = At().y;
        Step(5);
        EXPECT_EQ(At().y, height);
        Node("Hero").AddComponent(New<CharacterControllerComponent>());
        Step(5);
        EXPECT_LT(At().y, height);
    }

    TEST_F(PhysicsCharacter3DTest, GoesOnWhenTheWorldIsBuiltAnew) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(HeroNode(0.0f, 3.0f)));
        Step(5);
        Component<PhysicsWorld3DComponent>("World3D").SetUnitsPerMeter(2.0f);
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::InAir);
        Step(4 * kStepsPerSecond);
        // The capsule is now 0.9 units high over the floor at 0 and falls at half as many units a second
        EXPECT_NEAR(At().y, kHalfHeight, kNear);
        EXPECT_EQ(Hero().GetGroundState(), CharacterGroundState::OnGround);
    }

    TEST_F(PhysicsCharacter3DTest, ItsStepsAreTheSameWithOneAndEightThreads) {
        const auto run = [this](uint32_t threads) {
            String crates;
            for (int i = 0; i < 12; ++i) {
                crates += Format(R"(<node name="Crate{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}"/><component type="RigidBodyComponent"/>
                    <component type="BoxColliderComponent" density="10"><size x="0.6" y="0.6" z="0.6"/></component></components></node>)",
                                 i, 2.0f + 0.1f * static_cast<float>(i % 3), 0.3f + 0.6f * static_cast<float>(i / 3), 0.3f * static_cast<float>(i % 2));
            }
            Load(Format("{}{}{}{}{}", kWorld3D, ContactFloor3D(), HeroNode(), Slab("Step", 7.0f, 0.15f, 5.0f, 0.3f), crates));
            Physics3D().SetThreadCount(threads);
            Hero().SetMoveVelocity({3.0f, 0.0f, 0.2f});
            String lines;
            for (int step = 0; step < 3 * kStepsPerSecond; ++step) {
                Step();
                for (const StringView name : {"Hero", "Crate0", "Crate4", "Crate11"}) {
                    const Vec3 at = Require(Node(name).FindTransform()).GetPosition();
                    lines += Format("{:08x} {:08x} {:08x}\n", std::bit_cast<uint32_t>(at.x), std::bit_cast<uint32_t>(at.y), std::bit_cast<uint32_t>(at.z));
                }
            }
            return lines;
        };

        const String one = run(1);

        EXPECT_GT(At().x, 2.0f);
        EXPECT_EQ(run(8), one);
    }

    TEST_F(PhysicsCharacter3DTest, ASteadyWalkingStepAllocatesNothingOfTheEngines) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(HeroNode(-8.0f)));
        Physics3D().SetThreadCount(1);
        Walk(1.0f, 2.0f);
        const uint64_t joltBefore = JoltRuntime::GetMemoryStats().allocatedBlocks;
        const AllocCount made = CountAllocations([&] {
            for (int step = 0; step < kStepsPerSecond; ++step) {
                Hero().SetMoveVelocity({1.0f, 0.0f, 0.0f});
                Step();
            }
        });
        const uint64_t jolt = JoltRuntime::GetMemoryStats().allocatedBlocks - joltBefore;
        EXPECT_NEAR(At().x, -5.0f, 0.1f);
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(made.count, jolt);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

}  // namespace BECore::Tests
