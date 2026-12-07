#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <EASTL/algorithm.h>
#include <Physics/Box2dRuntime.h>
#include <Physics/PhysicsSimulation.h>
#include <Physics/PhysicsWorld2D.h>
#include <Stress/BallField.h>
#include <Stress/Components/StressPhysicsComponent.h>
#include <gtest/gtest.h>
#include <tests/StressSceneFixture.h>

namespace BECore::Stress::Tests {

    namespace {

        constexpr const char* kSceneName = "StressPhysics";
        /// The bodies of the scene besides the balls: the box and the static one of the shelves
        constexpr int32_t kOtherBodies = 2;

        class StressPhysicsTest : public StressSceneFixture {
        protected:
            void StartPhysics(const Vector<String>& arguments = {}) {
                Vector<String> all{"--stress-scene=physics"};
                all.insert(all.end(), arguments.begin(), arguments.end());
                ASSERT_NO_FATAL_FAILURE(StartGame(all));
            }

            /// Frames of one fixed step each
            void Step(int steps = 1) {
                for (int i = 0; i < steps; ++i) {
                    CoreManager::GetTime().Advance(CoreManager::GetTime().GetFixedDeltaTime());
                    _manager->UpdateAll();
                }
            }

            SceneNode& Field() const {
                return StressSceneFixture::Field(kSceneName);
            }

            SceneNode& Node(PoolString name) const {
                for (const auto& node : GetScene(kSceneName).GetRootNode().GetChildren()) {
                    if (node->GetName() == name) {
                        return *node;
                    }
                }
                ADD_FAILURE() << "no node " << name.CStr();
                return GetScene(kSceneName).GetRootNode();
            }

            size_t Balls() const {
                return Field().GetComponent<StressPhysicsComponent>()->GetBallCount();
            }

            static bool Ready() {
                return StressGame::GetActive()->IsReadyToMeasure();
            }

            /// Steps until the scene is ready to measure; the steps it took, @p limit when it is not by then
            int StepUntilReady(int limit) {
                int steps = 0;
                while (!Ready() && steps < limit) {
                    Step();
                    ++steps;
                }
                return steps;
            }

            /// The numbers of the ball nodes, which are given in the order the nodes are made, ascending
            Vector<uint64_t> BallIds() const {
                Vector<uint64_t> ids;
                for (const auto& node : Field().GetChildren()) {
                    if (node->GetName() == "Ball"_intern) {
                        ids.push_back(node->GetRuntimeId());
                    }
                }
                eastl::sort(ids.begin(), ids.end());
                return ids;
            }

            /// How many of @p ids are balls still
            size_t Kept(const Vector<uint64_t>& ids) const {
                const Vector<uint64_t> now = BallIds();
                return static_cast<size_t>(eastl::count_if(ids.begin(), ids.end(), [&now](uint64_t id) { return eastl::binary_search(now.begin(), now.end(), id); }));
            }

            void ExpectSteadyChurnFramesToAllocateNothing(const char* mode) {
                constexpr uint32_t kBalls = 100;
                constexpr uint32_t kChurned = 7;
                constexpr int kRound = (kBalls + kChurned - 1) / kChurned;  // the steps that replace every ball
                constexpr int kWarmupRounds = 20;
                constexpr int kMeasuredRounds = 4;
                // One thread: on several, a worker asks Box2D for a block the first time it has such work, however late that is
                StartPhysics({"--stress-count=100", "--stress-churn=7", "--stress-physics-threads=1", Format("--stress-physics-mode={}", mode)});
                ASSERT_LT(StepUntilReady(static_cast<int>(kSettledReadySteps)), static_cast<int>(kSettledReadySteps));
                const auto frames = [this](int count) {
                    for (int frame = 0; frame < count; ++frame) {
                        Step();
                        Draw();
                    }
                };
                frames(kWarmupRounds * kRound);
                const uint64_t heapBlocks = Box2dRuntime::GetMemoryStats().heapBlocks;
                BECore::Tests::ExpectNoAllocations([&] { frames(kMeasuredRounds * kRound); });
                EXPECT_EQ(Box2dRuntime::GetMemoryStats().heapBlocks, heapBlocks);
                EXPECT_EQ(Balls(), kBalls);
            }

            const PhysicsWorld2D& World() const {
                return *GetScene(kSceneName).FindSystem<PhysicsWorld2D>();
            }

            Vec2 BoxPosition() const {
                return Node("Box"_intern).GetComponent<TransformComponent>()->GetPosition2D();
            }

            BallField FieldOf(uint32_t count) const {
                const Scene& scene = GetScene(kSceneName);
                return BallField(count, FieldView{scene.GetViewWidth(), scene.GetViewHeight()});
            }

            /// The centre of every ball is between the walls, where the box is now
            void ExpectEveryBallInTheBox(uint32_t count) const {
                const Rect box = FieldOf(count).GetBox();
                const Vec2 moved = BoxPosition();
                size_t outside = 0;
                size_t balls = 0;
                for (const auto& node : Field().GetChildren()) {
                    if (node->GetName() != "Ball"_intern) {
                        continue;
                    }
                    ++balls;
                    const Vec2 at = node->GetComponent<TransformComponent>()->GetPosition2D() - moved;
                    outside += at.x > box.x && at.x < box.x + box.w && at.y > box.y && at.y < box.y + box.h ? 0 : 1;
                }
                EXPECT_EQ(balls, count);
                EXPECT_EQ(outside, 0u);
            }
        };

    }  // namespace

    TEST_F(StressPhysicsTest, TheFlagOpensTheSceneWithABodyPerBall) {
        StartPhysics({"--stress-count=64"});
        EXPECT_EQ(StressGame::GetActive()->GetSceneName(), "StressPhysics"_intern);
        Step();
        Draw();

        const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
        EXPECT_TRUE(report.built);
        EXPECT_EQ(report.bodies, 64 + kOtherBodies);
        EXPECT_EQ(Balls(), 64u);
        // A sprite per ball and the four walls
        EXPECT_EQ(_renderer->calls.size(), 64u + 4u);
    }

    TEST_F(StressPhysicsTest, TheWallsOfTheFileStandAroundTheBoxOfTheBalls) {
        StartPhysics({"--stress-count=1"});
        const Rect box = FieldOf(1).GetBox();
        const auto wall = [this](PoolString name) {
            for (const auto& node : Node("Box"_intern).GetChildren()) {
                if (node->GetName() == name) {
                    const Vec2 at = node->GetComponent<TransformComponent>()->GetPosition2D();
                    const Vec2 size = node->GetComponent<RectComponent>()->GetSize();
                    return Rect{at.x, at.y, size.x, size.y};
                }
            }
            ADD_FAILURE() << "no wall " << name.CStr();
            return Rect{};
        };
        EXPECT_FLOAT_EQ(wall("Left"_intern).x + wall("Left"_intern).w, box.x);
        EXPECT_FLOAT_EQ(wall("Right"_intern).x, box.x + box.w);
        EXPECT_FLOAT_EQ(wall("Top"_intern).y + wall("Top"_intern).h, box.y);
        EXPECT_FLOAT_EQ(wall("Floor"_intern).y, box.y + box.h);
    }

    TEST_F(StressPhysicsTest, AChangedCountLaysThatManyBallsAnew) {
        StartPhysics({"--stress-count=10"});
        Step(20);
        for (const uint32_t count : {300u, 5u, 0u, 40u}) {
            SCOPED_TRACE(count);
            SetCount(count);
            Step();
            EXPECT_EQ(Balls(), count);
            EXPECT_EQ(Field().GetChildren().size(), count);
            EXPECT_EQ(PhysicsSimulation::GetInstance().MakeReport().bodies, static_cast<int32_t>(count) + kOtherBodies);
        }
    }

    TEST_F(StressPhysicsTest, TheShakenBoxKeepsEveryBallInsideAwakeAndTouching) {
        constexpr int kSteps = 4 * static_cast<int>(kShakePeriodSteps);
        BECore::Tests::LogRecorder log;
        StartPhysics({"--stress-count=100"});
        for (const uint32_t count : {100u, 1u, 3000u}) {
            SCOPED_TRACE(count);
            SetCount(count);
            // Not a whole number of periods, so that the box is seen away from where it stands
            Step(kSteps + static_cast<int>(kShakePeriodSteps) / 4);
            ExpectEveryBallInTheBox(count);
            const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
            // The balls and the box; the static body is never awake
            EXPECT_EQ(report.awakeBodies, static_cast<int32_t>(count) + 1);
            if (count > 1) {
                EXPECT_GT(report.contacts, 0);
            }
        }
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(StressPhysicsTest, TheShakeRepeatsWithoutDriftAndStartsAnewWithTheCount) {
        StartPhysics({"--stress-count=20"});
        const Vec2 rest = BoxPosition();
        const float radius = FieldOf(20).GetRadius();
        // Well past the rounding of one step, far inside what a drift of the periods would give
        const float tolerance = 0.01f * radius;
        for (const uint64_t steps : {15u, 30u, 10u * kShakePeriodSteps}) {
            Step(static_cast<int>(steps - World().GetStepCount() % steps));
            const Vec2 expected = rest + ShakeOffset(World().GetStepCount(), radius);
            EXPECT_NEAR(BoxPosition().x, expected.x, tolerance) << World().GetStepCount();
            EXPECT_NEAR(BoxPosition().y, expected.y, tolerance) << World().GetStepCount();
        }
        Step(7);
        SetCount(21);
        Step();
        const Vec2 first = rest + ShakeOffset(1, FieldOf(21).GetRadius());
        EXPECT_NEAR(BoxPosition().x, first.x, tolerance);
        EXPECT_NEAR(BoxPosition().y, first.y, tolerance);
    }

    TEST_F(StressPhysicsTest, SettledBallsFallAsleepOnTheirShelvesAndAreReadyOnlyThen) {
        // Far below the cap: what the pile of columns takes to come to rest
        constexpr int kStepsToSleep = 120;
        BECore::Tests::LogRecorder log;
        StartPhysics({"--stress-count=100", "--stress-physics-mode=settled"});
        for (const uint32_t count : {100u, 2000u}) {
            SCOPED_TRACE(count);
            SetCount(count);
            int steps = 0;
            do {
                Step();
                ++steps;
                if (Ready()) {
                    EXPECT_EQ(PhysicsSimulation::GetInstance().MakeReport().awakeBodies, 0);
                }
            } while (!Ready() && steps < kStepsToSleep);
            EXPECT_TRUE(Ready());
            const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
            EXPECT_EQ(report.awakeBodies, 0);
            EXPECT_GT(report.contacts, 0);
            EXPECT_EQ(report.bodies, static_cast<int32_t>(count) + kOtherBodies);
            ExpectEveryBallInTheBox(count);
        }
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(StressPhysicsTest, TheShakenBoxIsReadyAfterItsStepsAndAgainAfterAChange) {
        StartPhysics({"--stress-count=20"});
        EXPECT_FALSE(Ready());
        EXPECT_EQ(StepUntilReady(1000), static_cast<int>(kShakenReadySteps) + 1);
        SetCount(30);
        EXPECT_FALSE(Ready());
        EXPECT_EQ(StepUntilReady(1000), static_cast<int>(kShakenReadySteps) + 1);
    }

    TEST_F(StressPhysicsTest, EveryOtherSceneIsReadyAtOnce) {
        StartGame({"--stress-count=5"});
        EXPECT_TRUE(Ready());
        StressGame::GetActive()->GetState().SetScene(StressScene::Physics);
        EXPECT_FALSE(Ready());
        StressGame::GetActive()->GetState().SetScene(StressScene::Ui);
        EXPECT_TRUE(Ready());
    }

    TEST_F(StressPhysicsTest, ChurnWaitsUntilReadyAndThenReplacesTheOldestBallsEveryStep) {
        constexpr size_t kBalls = 40;
        constexpr size_t kChurned = 3;
        StartPhysics({"--stress-count=40", "--stress-churn=3"});
        Step();
        const Vector<uint64_t> first = BallIds();
        Vector<uint64_t> before = first;
        while (!Ready()) {
            ASSERT_EQ(Kept(first), kBalls);
            before = BallIds();
            Step();
        }
        EXPECT_EQ(Kept(before), kBalls - kChurned);
        // The oldest go: those of the lowest numbers
        const Vector<uint64_t> now = BallIds();
        EXPECT_FALSE(eastl::binary_search(now.begin(), now.end(), before[kChurned - 1]));
        EXPECT_TRUE(eastl::binary_search(now.begin(), now.end(), before[kChurned]));
        Step(4);
        EXPECT_EQ(Kept(first), kBalls - 5 * kChurned);
        EXPECT_EQ(Balls(), kBalls);
        EXPECT_EQ(PhysicsSimulation::GetInstance().MakeReport().bodies, static_cast<int32_t>(kBalls) + kOtherBodies);
    }

    TEST_F(StressPhysicsTest, ABallOfAChurnTakesThePlaceOfTheOneItReplaces) {
        StartPhysics({"--stress-count=30", "--stress-churn=1000", "--stress-physics-mode=settled"});
        const auto places = [this] {
            Vector<Vec2> all;
            for (const auto& node : Field().GetChildren()) {
                if (node->GetName() == "Ball"_intern) {
                    all.push_back(node->GetComponent<TransformComponent>()->GetPosition2D());
                }
            }
            eastl::sort(all.begin(), all.end(), [](Vec2 a, Vec2 b) { return a.x != b.x ? a.x < b.x : a.y < b.y; });
            return all;
        };
        ASSERT_LT(StepUntilReady(static_cast<int>(kSettledReadySteps)), static_cast<int>(kSettledReadySteps));
        const Vector<uint64_t> ids = BallIds();
        const Vector<Vec2> before = places();
        const float tolerance = 0.1f * FieldOf(30).GetRadius();
        // A churn above the count replaces every ball
        Step();
        EXPECT_EQ(Kept(ids), 0u);
        const Vector<Vec2> after = places();
        ASSERT_EQ(after.size(), before.size());
        for (size_t i = 0; i < after.size(); ++i) {
            EXPECT_NEAR(after[i].x, before[i].x, tolerance) << i;
            EXPECT_NEAR(after[i].y, before[i].y, tolerance) << i;
        }
    }

    TEST_F(StressPhysicsTest, ASteadyChurnFrameOfTheShakenBoxAllocatesNothing) {
        ExpectSteadyChurnFramesToAllocateNothing("shaken");
    }

    TEST_F(StressPhysicsTest, ASteadyChurnFrameOfTheSettledPileAllocatesNothing) {
        ExpectSteadyChurnFramesToAllocateNothing("settled");
    }

    TEST_F(StressPhysicsTest, TheThreadsOfTheFlagAreThoseTheWorldRunsWith) {
        StartPhysics({"--stress-count=10", "--stress-physics-threads=1"});
        Step();
        EXPECT_EQ(World().GetThreadCount(), 1u);
    }

}  // namespace BECore::Stress::Tests
