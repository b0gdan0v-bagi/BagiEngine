// A character that walks to a point: CharacterControllerComponent::WalkTo() over the paths of the world

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Scene/Origin/OriginShiftComponent.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <LuauHost/ScriptComponent.h>
#include <Physics/Components/CharacterControllerComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Jolt/JoltRuntime.h>
#include <cmath>
#include <limits>

namespace BECore::Tests {

    namespace {

        /// The radius and half a metre of HeroNode(), and the room a character keeps around it
        constexpr float kDefaultReach = 0.82f;
        constexpr int kWalkSteps = 20 * kStepsPerSecond;

        String HeroNode() {
            return R"(<node name="Hero"><components><component type="TransformComponent" y="0.9"/><component type="CharacterControllerComponent"/>
                <component type="CapsuleColliderComponent" radius="0.3" height="1.8"/></components></node>)";
        }

        /// A wall across the way from the origin along X, at x = 3, from z = -3 to 3
        String Wall() {
            return StaticBox3D("Wall", {3.0f, 1.0f, 0.0f}, {0.4f, 2.0f, 6.0f});
        }

        class PhysicsWalk3DTest : public PhysicsContactScene3DTest {
        protected:
            /// The floor, the hero and @p nodes, not stepped: the world is not built yet
            void LoadFloor(StringView nodes) {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, ContactFloor3D(), HeroNode(), nodes)));
            }

            /// LoadFloor() stepped once so that the character is there
            void LoadOnFloor(StringView nodes = {}) {
                ASSERT_NO_FATAL_FAILURE(LoadFloor(nodes));
                Step();
            }

            CharacterControllerComponent& Hero() const {
                return Component<CharacterControllerComponent>("Hero");
            }

            Vec3 At() const {
                return Require(Node("Hero").FindTransform()).GetPosition();
            }

            float DistanceTo(const Vec3& point) const {
                return std::hypot(point.x - At().x, point.z - At().z);
            }

            /// Steps until the walk is over, at most @p most steps; @p each runs before every step
            template <typename TEach>
            int WalkOn(const TEach& each, int most = kWalkSteps) {
                int steps = 0;
                for (; steps < most && Hero().GetWalkState() == CharacterWalkState::Walking; ++steps) {
                    each();
                    Step();
                }
                return steps;
            }

            int WalkOn() {
                return WalkOn([] {});
            }
        };

    }  // namespace

    TEST_F(PhysicsWalk3DTest, ArrivesRoundAWallAtItsSpeed) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Wall()));
        const Vec3 target{6.0f, 0.0f, 0.0f};
        ASSERT_TRUE(Hero().WalkTo(target));
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Walking);

        float widest = 0.0f;
        float fastest = 0.0f;
        const int steps = WalkOn([this, &widest, &fastest] {
            widest = eastl::max(widest, std::abs(At().z));
            fastest = eastl::max(fastest, std::hypot(Hero().GetVelocity().x, Hero().GetVelocity().z));
        });

        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Arrived);
        EXPECT_LE(DistanceTo(target), kDefaultReach);
        EXPECT_GT(widest, 3.2f);
        EXPECT_NEAR(fastest, 4.0f, 0.05f);
        // Round the wall is some 9 m
        EXPECT_LT(steps, 3 * kStepsPerSecond);

        // It stands where it arrived
        const Vec3 arrived = At();
        Step(kStepsPerSecond);
        EXPECT_NEAR(DistanceTo(arrived), 0.0f, 0.01f);
    }

    TEST_F(PhysicsWalk3DTest, AMoveVelocityWrittenEveryStepNeitherTurnsItNorIsWritten) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Wall()));
        const Vec3 target{6.0f, 0.0f, 0.0f};
        CharacterWalkOptions slow;
        slow.speed = 2.0f;
        ASSERT_TRUE(Hero().WalkTo(target, slow));

        const Vec3 other{-3.0f, 0.0f, 1.0f};
        WalkOn([this, &other] { Hero().SetMoveVelocity(other); });

        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Arrived);
        EXPECT_EQ(Hero().GetMoveVelocity(), other);
        // The walk is over, so the field walks it again
        const float x = At().x;
        Step(kStepsPerSecond / 2);
        EXPECT_NEAR(At().x, x - 1.5f, 0.1f);
    }

    TEST_F(PhysicsWalk3DTest, AReachShorterThanAStepIsReachedWithoutOvershoot) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor());
        const Vec3 target{2.13f, 0.0f, 1.07f};
        CharacterWalkOptions exact;
        exact.reach = 0.001f;
        ASSERT_TRUE(Hero().WalkTo(target, exact));

        WalkOn();

        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Arrived);
        EXPECT_LE(DistanceTo(target), exact.reach);
    }

    TEST_F(PhysicsWalk3DTest, StopWalkLeavesItWhereItIs) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor());
        ASSERT_TRUE(Hero().WalkTo({8.0f, 0.0f, 0.0f}));
        Step(kStepsPerSecond / 2);

        Hero().StopWalk();
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Idle);
        const float x = At().x;
        EXPECT_GT(x, 1.0f);
        Step(kStepsPerSecond);

        EXPECT_NEAR(At().x, x, 0.01f);
    }

    TEST_F(PhysicsWalk3DTest, GoesRoundAWallThatIsPutAcrossItsWay) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor());
        const Vec3 target{8.0f, 0.0f, 0.0f};
        ASSERT_TRUE(Hero().WalkTo(target));
        Step(kStepsPerSecond / 4);
        ASSERT_LT(At().x, 2.0f);

        Insert(Wall());
        float widest = 0.0f;
        WalkOn([this, &widest] { widest = eastl::max(widest, std::abs(At().z)); });

        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Arrived);
        EXPECT_GT(widest, 3.2f);
        EXPECT_LE(DistanceTo(target), kDefaultReach);
    }

    TEST_F(PhysicsWalk3DTest, AWayThatIsClosedEndsStuck) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor());
        ASSERT_TRUE(Hero().WalkTo({8.0f, 0.0f, 0.0f}));
        Step(kStepsPerSecond / 4);

        // From one edge of the floor to the other
        Insert(StaticBox3D("Fence", {4.0f, 1.0f, 0.0f}, {0.4f, 2.0f, 21.0f}));
        const int steps = WalkOn();

        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Stuck);
        // It gets to the fence, and gives up only after a while there
        EXPECT_GT(steps, kStepsPerSecond);
        EXPECT_LT(At().x, 3.6f);
    }

    TEST_F(PhysicsWalk3DTest, ThereIsNoWalkWithoutACharacterAPathOrNumbersThatCanBeUsed) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), HeroNode())));
        const Vec3 target{3.0f, 0.0f, 0.0f};
        EXPECT_FALSE(Hero().WalkTo(target)) << "no character before the first step";
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Idle);
        Step();
        ASSERT_TRUE(Hero().WalkTo(target));

        EXPECT_FALSE(Hero().WalkTo({40.0f, 0.0f, 0.0f})) << "off the floor";
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Idle) << "a refused walk ends the one before it";
        constexpr float kNone = std::numeric_limits<float>::quiet_NaN();
        EXPECT_FALSE(Hero().WalkTo({kNone, 0.0f, 0.0f}));
        for (const float value : {kNone, -1.0f, std::numeric_limits<float>::infinity()}) {
            CharacterWalkOptions speed;
            speed.speed = value;
            EXPECT_FALSE(Hero().WalkTo(target, speed)) << value;
            CharacterWalkOptions reach;
            reach.reach = value;
            EXPECT_FALSE(Hero().WalkTo(target, reach)) << value;
        }
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Idle);
    }

    TEST_F(PhysicsWalk3DTest, ACharacterThatIsDroppedForgetsItsWalk) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor());
        ASSERT_TRUE(Hero().WalkTo({8.0f, 0.0f, 0.0f}));
        Step();

        Hero().SetEnabled(false);
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Idle);
        Hero().SetEnabled(true);
        Step(2);
        const float x = At().x;
        Step(kStepsPerSecond / 2);

        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Idle);
        EXPECT_NEAR(At().x, x, 0.01f);
    }

    TEST_F(PhysicsWalk3DTest, AnOriginShiftInTheMiddleOfAWalkMovesItsPath) {
        constexpr float kShift = 16.0f;
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", Wall(), R"(<node name="Focus"><components><component type="TransformComponent"/>
            <component type="OriginShiftComponent" shiftDistance="10"/></components></node>)")));
        ASSERT_TRUE(Hero().WalkTo({6.0f, 0.0f, 0.0f}));
        Step(kStepsPerSecond / 2);

        Component<TransformComponent>("Focus").SetPosition({kShift, 0.0f, 0.0f});
        WalkOn();

        ASSERT_EQ(Main().GetOrigin().x, static_cast<double>(kShift));
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Arrived);
        EXPECT_LE(DistanceTo({6.0f - kShift, 0.0f, 0.0f}), kDefaultReach);
    }

    TEST_F(PhysicsWalk3DTest, FollowingAPathAllocatesNothingOfTheEngines) {
        ASSERT_NO_FATAL_FAILURE(LoadFloor(Wall()));
        // Blocks that a worker's thread asks for are not on the counter of this one
        Physics3D().SetThreadCount(1);
        Step();
        CharacterWalkOptions slow;
        slow.speed = 1.0f;
        ASSERT_TRUE(Hero().WalkTo({6.0f, 0.0f, 0.0f}, slow));
        Step(2 * kStepsPerSecond);
        const uint64_t joltBefore = JoltRuntime::GetMemoryStats().allocatedBlocks;
        const AllocCount made = CountAllocations([&] { Step(kStepsPerSecond); });
        const uint64_t jolt = JoltRuntime::GetMemoryStats().allocatedBlocks - joltBefore;
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Walking);
        if constexpr (AllocTracker::kEnabled) {
            EXPECT_EQ(made.count, jolt);
        } else {
            GTEST_SKIP() << kNoAllocTracker;
        }
    }

    namespace {

        class PhysicsWalk3DScriptTest : public ScriptSceneTest {
        protected:
            PhysicsWalk3DScriptTest() : ScriptSceneTest("physics_walk_3d") {}
        };

    }  // namespace

    TEST_F(PhysicsWalk3DScriptTest, AScriptWalksACharacterToAPoint) {
        WriteScript("walk.luau", R"(
function S:update()
    self.frames = (self.frames or 0) + 1
    if self.frames < 2 then return end
    local hero = self:node("Hero"):component("CharacterControllerComponent")
    if self.frames == 2 then
        self:note(hero:GetWalkState() .. " " .. tostring(hero:WalkTo(vector.create(2, 0, 0), { speed = 3 })) .. " " .. hero:GetWalkState())
    elseif hero:GetWalkState() == "Arrived" and not self.arrived then
        self.arrived = true
        self:note("Arrived")
        hero:StopWalk()
        self:note(hero:GetWalkState())
    end
end)");
        Load(Format("{}{}{}{}", kWorld3D, ContactFloor3D(), HeroNode(), ScriptNode("Actor", "walk.luau")));

        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            Frame();
        }

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "Idle true Walking Arrived Idle");
    }

}  // namespace BECore::Tests
