// The character of a 3D world: how it walks, climbs, falls and jumps, what keeps a node from being one, what takes it out of the world, and that its steps are the same
// with any number of threads

#include <BECore/Physics/PhysicsDebugDrawTestSupport.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/ScenePick.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Events/InputEvents.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/CharacterControllerComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Jolt/JoltRuntime.h>
#include <Physics/PhysicsQueries3D.h>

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

        /// Keeps the actions heard, as "action value"
        class ActionRecorder : public SubscriptionHolder {
        public:
            ActionRecorder() {
                Subscribe<InputEvents::ActionEvent, &ActionRecorder::OnAction>(this);
            }

            Vector<String> heard;

        private:
            void OnAction(const InputEvents::ActionEvent& event) {
                heard.push_back(Format("{} {}", event.action.CStr(), event.value.CStr()));
            }
        };

        /// A static sensor from x = @p x - 0.5 to @p x + 0.5 that sends "In" and "Out"
        String Zone(float x) {
            return Format(R"(<node name="Zone"><components><component type="TransformComponent" x="{}" y="1.1"/><component type="RigidBodyComponent" bodyType="Static"/>
                <component type="BoxColliderComponent" sensor="true" enterAction="In" exitAction="Out"><size x="1" y="2" z="4"/></component></components></node>)",
                          x);
        }

        /// A dynamic cube of side 0.6 at (@p x, @p y, 0)
        String Crate(float x, float y, float density, StringView name = "Crate") {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RigidBodyComponent"/>
                <component type="BoxColliderComponent" density="{}"><size x="0.6" y="0.6" z="0.6"/></component></components></node>)",
                          name, x, y, density);
        }

        class PhysicsCharacter3DTest : public PhysicsModelScene3DTest {
        protected:
            void TearDown() override {
                PhysicsModelScene3DTest::TearDown();
                CoreManager::GetRendererManager().SetRenderer({});
            }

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

            float CrateX() const {
                return Require(Node("Crate").FindTransform()).GetPosition().x;
            }

            float CrateHeight() const {
                return Require(Node("Crate").FindTransform()).GetPosition().y;
            }

            /// "a>b" of each contact of @p kind that names the node Hero on either side
            Vector<String> OfHero(PhysicsContactKind kind) const {
                Vector<String> names;
                for (const PhysicsContact& contact : Contacts(kind)) {
                    if (NameOf(contact.a) == "Hero" || NameOf(contact.b) == "Hero") {
                        names.push_back(Format("{}>{}", NameOf(contact.a).c_str(), NameOf(contact.b).c_str()));
                    }
                }
                return names;
            }

            /// Steps until the hero has a contact of @p kind
            void StepUntilHero(PhysicsContactKind kind, int most = 5 * kStepsPerSecond) {
                for (int i = 0; i < most; ++i) {
                    Step();
                    if (!OfHero(kind).empty()) {
                        return;
                    }
                }
                FAIL() << "the hero had no contact of the kind " << EnumUtils<PhysicsContactKind>::ToString(kind).data() << " in " << most << " steps";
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
        const String twin = node("Twin", Format(R"(<component type="TransformComponent" x="4" y="5"/>{}{}{})", kController, kController, kCapsule));
        LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}{}{}{}{}{}", naked, bodied, hollow, meshed, squashed, mover, twin)));
        Step(3);
        LogEvent::Flush();

        const ContentFindings findings = Validate();

        const std::initializer_list<Pair<StringView, StringView>> refused{{"Naked", "no TransformComponent"},
                                                                          {"Bodied", "a RigidBodyComponent too"},
                                                                          {"Hollow", "no collider that is no sensor"},
                                                                          {"Meshed", "a mesh cannot be the shape"},
                                                                          {"Squashed", "a scale of the node or above it"},
                                                                          {"Mover/Rider", "a body that is not static"},
                                                                          {"Twin", "another CharacterControllerComponent"}};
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
        // The first controller of the twin is its character still
        EXPECT_LT(Require(Node("Twin").FindTransform()).GetPosition().y, 5.0f);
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
        EXPECT_EQ(JoltSystem().GetNumBodies(), 2u);  // the floor and the hero: the ground node has no shape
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

    TEST_F(PhysicsCharacter3DTest, ASensorSeesItWalkInAndOutAndIsToldWhenItIsTakenOutOfTheWorld) {
        ActionRecorder actions;
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(), Zone(2.0f))));
        const Vector<String> in{"Zone>Hero"};

        Hero().SetMoveVelocity({3.0f, 0.0f, 0.0f});
        ASSERT_NO_FATAL_FAILURE(StepUntilHero(PhysicsContactKind::SensorBegin));
        const PhysicsContact begin = Only(PhysicsContactKind::SensorBegin, "Zone", "Hero");
        EXPECT_EQ(begin.b.bodyNode.Get(), &Node("Hero"));
        EXPECT_EQ(begin.b.collider.Get(), &Component<CapsuleColliderComponent>("Hero"));
        ASSERT_NO_FATAL_FAILURE(StepUntilHero(PhysicsContactKind::SensorEnd));
        EXPECT_EQ(OfHero(PhysicsContactKind::SensorEnd), in);
        EXPECT_EQ(actions.heard, (Vector<String>{"In Hero", "Out Hero"}));

        Hero().SetMoveVelocity({-3.0f, 0.0f, 0.0f});
        ASSERT_NO_FATAL_FAILURE(StepUntilHero(PhysicsContactKind::SensorBegin));
        Hero().SetMoveVelocity({});
        Hero().SetEnabled(false);
        Step();
        EXPECT_EQ(OfHero(PhysicsContactKind::SensorEnd), in) << "disabled";
        Hero().SetEnabled(true);
        Step();
        EXPECT_EQ(OfHero(PhysicsContactKind::SensorBegin), in);
        Node("Hero").RemoveComponent("CharacterControllerComponent"_intern);
        Step();
        EXPECT_EQ(OfHero(PhysicsContactKind::SensorEnd), in) << "removed";
    }

    TEST_F(PhysicsCharacter3DTest, ADynamicBodyThatTouchesItIsAContactOfBoth) {
        ActionRecorder actions;
        const String shape = R"(<component type="BoxColliderComponent" reportContacts="true" enterAction="Bumped" exitAction="Freed"><size x="0.8" y="1.8" z="0.8"/></component>)";
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(0.0f, kHalfHeight, {}, shape), Crate(0.0f, 2.5f, 10.0f))));

        ASSERT_NO_FATAL_FAILURE(StepUntilHero(PhysicsContactKind::BeginTouch));
        const PhysicsContact begin = Only(PhysicsContactKind::BeginTouch, "Hero", "Crate");
        const PhysicsContactSide& hero = NameOf(begin.a) == "Hero" ? begin.a : begin.b;
        EXPECT_EQ(hero.bodyNode.Get(), &Node("Hero"));
        EXPECT_EQ(hero.collider.Get(), &Component<BoxColliderComponent>("Hero"));
        EXPECT_EQ(actions.heard, (Vector<String>{"Bumped Crate"}));

        Node("Hero").RemoveComponent("CharacterControllerComponent"_intern);
        Step();
        EXPECT_EQ(OfHero(PhysicsContactKind::EndTouch).size(), 1u);
        EXPECT_EQ(actions.heard, (Vector<String>{"Bumped Crate", "Freed Crate"}));
    }

    TEST_F(PhysicsCharacter3DTest, ACrateAsleepOnItsHeadFallsWhenItWalksOrIsPutAway) {
        const String shape = R"(<component type="BoxColliderComponent"><size x="0.8" y="1.8" z="0.8"/></component>)";
        for (const bool put : {false, true}) {
            ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(0.0f, kHalfHeight, {}, shape), Crate(0.0f, 2.15f, 10.0f))));
            Step(3 * kStepsPerSecond);
            ASSERT_NEAR(CrateHeight(), 2.1f, kNear);
            const JPH::BodyID crate = Physics3D().GetState().bodies.Get(Component<RigidBodyComponent>("Crate")).body;
            ASSERT_FALSE(JoltSystem().GetBodyInterface().IsActive(crate));

            if (put) {
                Put({5.0f, kHalfHeight, 0.0f});
            } else {
                Hero().SetMoveVelocity({3.0f, 0.0f, 0.0f});
            }
            Step(2 * kStepsPerSecond);

            EXPECT_LT(CrateHeight(), 0.5f) << (put ? "put away" : "walked away");
        }
    }

    // A character that leaves what rests on it faster than its contacts give pushes nothing, so only the wake of its move lets that fall too
    TEST_F(PhysicsCharacter3DTest, WhatSleepsOnEveryCharacterThatFallsInAStepFallsWithIt) {
        const String shape = R"(<component type="BoxColliderComponent"><size x="0.8" y="1.8" z="0.8"/></component>)";
        const String other =
            Format(R"(<node name="Other"><components><component type="TransformComponent" x="4" y="3.9"/><component type="CharacterControllerComponent"/>{}</components></node>)", shape);
        ASSERT_NO_FATAL_FAILURE(
            LoadOnFloor(Format("{}{}{}{}{}", Slab("Ledge", 2.0f, 2.75f, 6.0f, 0.5f), HeroNode(0.0f, 3.9f, {}, shape), other, Crate(0.0f, 5.15f, 10.0f), Crate(4.0f, 5.15f, 10.0f, "OtherCrate"))));
        Step(3 * kStepsPerSecond);
        for (const StringView crate : {"Crate", "OtherCrate"}) {
            ASSERT_FALSE(JoltSystem().GetBodyInterface().IsActive(Physics3D().GetState().bodies.Get(Component<RigidBodyComponent>(crate)).body));
        }

        // So strong that the first step of the fall is faster than any contact pushes back
        Component<PhysicsWorld3DComponent>("World3D").SetGravity({0.0f, -200.0f, 0.0f});
        Require(Node("Ledge").FindTransform()).SetPosition({30.0f, 2.75f, 0.0f});
        Step(2 * kStepsPerSecond);

        EXPECT_LT(CrateHeight(), 2.5f);
        EXPECT_LT(Require(Node("OtherCrate").FindTransform()).GetPosition().y, 2.5f);
    }

    TEST_F(PhysicsCharacter3DTest, PushesACrateAsHardAsMaxPushForceAndNoHarder) {
        for (const float density : {10.0f, 2000.0f}) {
            ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(), Crate(1.0f, 0.3f, density))));
            Walk(2.0f, 1.5f);
            if (density < 100.0f) {
                EXPECT_GT(CrateX(), 1.5f);
            } else {
                EXPECT_NEAR(CrateX(), 1.0f, kNear) << "the body the others meet pushes nothing of its own";
                EXPECT_LT(At().x, 0.45f);
            }
        }
    }

    TEST_F(PhysicsCharacter3DTest, RayCastsAndOverlapsMeetItWhereItIs) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(HeroNode()));
        Walk(2.0f, 1.0f);
        const Vec3 from{-5.0f, kHalfHeight, 0.0f};
        const Vec3 to{8.0f, kHalfHeight, 0.0f};

        const PhysicsQueryHit hit = Require(Physics3D().RayCast(from, to));
        EXPECT_EQ(hit.node, &Node("Hero"));
        EXPECT_EQ(hit.bodyNode, &Node("Hero"));
        EXPECT_EQ(hit.collider, &Component<CapsuleColliderComponent>("Hero"));
        EXPECT_NEAR(hit.point.x, At().x - 0.3f, kNear);
        PhysicsQueryFilter withoutHero;
        withoutHero.ignoreBody = &Node("Hero");
        EXPECT_FALSE(Physics3D().RayCast(from, to, withoutHero));
        Vector<PhysicsQueryHit> hits;
        Physics3D().Overlap(PhysicsQueryShape::Sphere(0.1f), At(), {}, hits);
        ASSERT_EQ(hits.size(), 1u);
        EXPECT_EQ(hits[0].node, &Node("Hero"));
    }

    TEST_F(PhysicsCharacter3DTest, TwoCharactersBlockEachOther) {
        const String other = R"(<node name="Other"><components><component type="TransformComponent" x="2" y="0.9"/><component type="CharacterControllerComponent"/>
            <component type="CapsuleColliderComponent" radius="0.3" height="1.8"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", HeroNode(), other)));

        Walk(2.0f, 2.0f);

        const Vec3 stayed = Require(Node("Other").FindTransform()).GetPosition();
        EXPECT_NEAR(stayed.x, 2.0f, kNear);
        EXPECT_NEAR(At().x, stayed.x - 0.6f, 2.0f * kNear);
        EXPECT_NEAR(At().y, kHalfHeight, kNear);
    }

    TEST_F(PhysicsCharacter3DTest, InAWorldWithNoRoomForItsBodyItStillWalksAndSaysSoOnce) {
        LogRecorder log;
        const StringView world = R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" maxBodies="1"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", world, ContactFloor3D(), HeroNode())));

        Walk(2.0f, 1.0f);

        LogEvent::Flush();
        EXPECT_NEAR(At().x, 2.0f, 0.1f);
        EXPECT_EQ(log.Count(LogLevel::Error, {"no body for the character", "'Hero'", "maxBodies"}), 1u);
        EXPECT_FALSE(Physics3D().RayCast({-5.0f, kHalfHeight, 0.0f}, {8.0f, kHalfHeight, 0.0f}));
    }

    TEST_F(PhysicsCharacter3DTest, IsPickedAndOutlinedUnderItsColliderWhileEditingAndPlaying) {
        // Looks straight down from 10 m with a vertical angle of 90 degrees: +X is right on the 800 by 600 picture
        const StringView eye = R"(<node name="Eye"><components><component type="TransformComponent" y="10"><rotation x="-0.70710678" y="0" z="0" w="0.70710678"/></component>
            <component type="Camera3DComponent" fovYDegrees="90" nearPlane="1" farPlane="50"/></components></node>)";
        const IntrusivePtr<RecordingRenderer> renderer = New<RecordingRenderer>();
        renderer->width = 800.0f;
        renderer->height = 600.0f;
        CoreManager::GetRendererManager().SetRenderer(renderer);
        const ScopedDebugDraw debug;
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", eye, HeroNode())));
        // The middle of the capsule's upper round end lies 8.5 m under the eye
        const Vec2 top{400.0f, 300.0f};
        const float radius = 0.3f * 300.0f / 8.5f;
        const auto outline = [&] {
            Vector<GeometryVertex> near;
            for (const GeometryVertex& vertex : DrawDebugFrame(*renderer, Main())) {
                if (IsColor(vertex.color, b2_colorRoyalBlue)) {
                    EXPECT_LT(std::hypot(vertex.x - top.x, vertex.y - top.y), radius + 3.0f);
                    near.push_back(vertex);
                }
            }
            return near;
        };

        for (const bool built : {false, true}) {
            if (built) {
                Step();
            }
            ASSERT_EQ(Physics3D().IsBuilt(), built);
            const Vector<GeometryVertex> drawn = outline();
            EXPECT_TRUE(eastl::any_of(drawn.begin(), drawn.end(), [&](const GeometryVertex& vertex) { return std::hypot(vertex.x - top.x, vertex.y - top.y) > radius - 3.0f; })) << built;
            EXPECT_EQ(ScenePick::PickAt(Main(), top.x, top.y).node, &Node("Hero")) << built;
        }

        Hero().SetEnabled(false);
        EXPECT_TRUE(outline().empty());
        EXPECT_NE(ScenePick::PickAt(Main(), top.x, top.y).node, &Node("Hero"));
    }

}  // namespace BECore::Tests
