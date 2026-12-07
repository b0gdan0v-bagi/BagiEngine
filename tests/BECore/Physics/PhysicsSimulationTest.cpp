// The pause of the physics apart from the game, the single step under it and the report of the world (Physics/PhysicsSimulation)

#include <BECore/Edit/PlaySession.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Physics/Box2dRuntime.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/PhysicsSimulation.h>
#include <bit>
#include <cstdint>

namespace BECore::Tests {

    namespace {

        constexpr int kComparedSteps = 2 * kStepsPerSecond;
        constexpr int kWarmedSteps = 8;

        /// The switch of the process and the play session are put back after every case
        class PhysicsSimulationTest : public PhysicsSceneTest {
        protected:
            void SetUp() override {
                PhysicsSceneTest::SetUp();
                Simulation().SetPaused(false);
            }

            void TearDown() override {
                Simulation().SetPaused(false);
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                PhysicsSceneTest::TearDown();
            }

            static PhysicsSimulation& Simulation() {
                return PhysicsSimulation::GetInstance();
            }

            /// The scene, made the one the single step and the report look at
            void LoadActive(StringView nodes) {
                ASSERT_NO_FATAL_FAILURE(Load(nodes));
                EngineEnvironment::UseSceneManager(_manager);
            }

            /// Two balls above a floor, one off the centre of the other, so that they hit and turn
            void LoadPile() {
                ASSERT_NO_FATAL_FAILURE(LoadActive(Format("{}{}{}{}", kWorld, kFloor, kBall, BallNode("Second", 395.0f, 20.0f))));
            }

            /// The bits of where the steps put the two balls
            Array<uint32_t, 8> BallBits() const {
                Array<uint32_t, 8> bits{};
                size_t at = 0;
                for (const char* const name : {"Ball", "Second"}) {
                    const Vec2 position = PositionOf(name);
                    const Quat rotation = Component<TransformComponent>(name).GetRotation();
                    for (const float value : {position.x, position.y, rotation.z, rotation.w}) {
                        bits[at++] = std::bit_cast<uint32_t>(value);
                    }
                }
                return bits;
            }

            static Optional<PhysicsStepRefusal> Refusal(const std::expected<void, PhysicsStepRefusal>& result) {
                if (result) {
                    return {};
                }
                return result.error();
            }

            /// Both the question and the step answer @p refusal
            static void ExpectRefused(PhysicsStepRefusal refusal) {
                EXPECT_EQ(Refusal(Simulation().CheckStep()), Optional<PhysicsStepRefusal>(refusal));
                EXPECT_EQ(Refusal(Simulation().StepOnce()), Optional<PhysicsStepRefusal>(refusal));
            }
        };

    }  // namespace

    TEST_F(PhysicsSimulationTest, APausedWorldDoesNotMoveOverSimulationPasses) {
        ASSERT_NO_FATAL_FAILURE(LoadPile());
        Step(kWarmedSteps);
        const Array<uint32_t, 8> before = BallBits();
        const uint64_t steps = Physics().GetStepCount();

        Simulation().SetPaused(true);
        Step(kWarmedSteps);

        EXPECT_EQ(BallBits(), before);
        EXPECT_EQ(Physics().GetStepCount(), steps);

        Simulation().SetPaused(false);
        Step();
        EXPECT_NE(BallBits(), before);
    }

    TEST_F(PhysicsSimulationTest, SingleStepsGiveTheBitsOfAsManySimulationPasses) {
        ASSERT_NO_FATAL_FAILURE(LoadPile());
        Step(kComparedSteps);
        const Array<uint32_t, 8> passed = BallBits();

        ASSERT_NO_FATAL_FAILURE(LoadPile());
        Simulation().SetPaused(true);
        for (int step = 0; step < kComparedSteps; ++step) {
            ASSERT_TRUE(Simulation().StepOnce().has_value()) << step;
        }

        EXPECT_EQ(BallBits(), passed);
        EXPECT_EQ(Physics().GetStepCount(), static_cast<uint64_t>(kComparedSteps));
    }

    TEST_F(PhysicsSimulationTest, AStepIsRefusedWhileEditingFirstAndWhileNotPausedNext) {
        ASSERT_NO_FATAL_FAILURE(LoadPile());
        CoreManager::GetPlaySession().BeginEditing();
        ExpectRefused(PhysicsStepRefusal::NotPlaying);

        CoreManager::GetPlaySession().Reset();
        ExpectRefused(PhysicsStepRefusal::NotPaused);
        EXPECT_EQ(World().index1, 0);

        Simulation().SetPaused(true);
        EXPECT_TRUE(Simulation().CheckStep().has_value());
    }

    TEST_F(PhysicsSimulationTest, AStepNeedsAnActiveSceneWithAnEnabledWorld) {
        Simulation().SetPaused(true);
        ExpectRefused(PhysicsStepRefusal::NoWorld);

        ASSERT_NO_FATAL_FAILURE(LoadActive(kBall));
        ExpectRefused(PhysicsStepRefusal::NoWorld);

        ASSERT_NO_FATAL_FAILURE(LoadPile());
        Component<PhysicsWorld2DComponent>("World").SetEnabled(false);
        ExpectRefused(PhysicsStepRefusal::NoWorld);
    }

    TEST_F(PhysicsSimulationTest, AStepAnswersNoWorldWhenBox2dHasNoPlaceForOne) {
        ASSERT_NO_FATAL_FAILURE(LoadPile());
        Simulation().SetPaused(true);
        Vector<b2WorldId> taken;
        const b2WorldDef definition = b2DefaultWorldDef();
        for (b2WorldId world = b2CreateWorld(&definition); B2_IS_NON_NULL(world); world = b2CreateWorld(&definition)) {
            taken.push_back(world);
        }

        const Optional<PhysicsStepRefusal> refused = Refusal(Simulation().StepOnce());

        for (const b2WorldId world : taken) {
            b2DestroyWorld(world);
        }
        EXPECT_EQ(refused, Optional<PhysicsStepRefusal>(PhysicsStepRefusal::NoWorld));
    }

    TEST_F(PhysicsSimulationTest, TheReportCountsTheBuiltWorldOfTheActiveScene) {
        ASSERT_NO_FATAL_FAILURE(LoadActive(Format("{}{}{}", kWorld, kFloor, kBall)));
        Step(kWarmedSteps);

        PhysicsSimulationReport report = Simulation().MakeReport();
        EXPECT_TRUE(report.built);
        EXPECT_FALSE(report.paused);
        EXPECT_EQ(report.bodies, 2);
        EXPECT_EQ(report.awakeBodies, 1);
        EXPECT_EQ(report.contacts, 0);
        EXPECT_EQ(report.steps, static_cast<uint64_t>(kWarmedSteps));

        Step(kSettleSteps);
        report = Simulation().MakeReport();
        EXPECT_EQ(report.contacts, 1);
        EXPECT_EQ(report.awakeBodies, 0);
    }

    TEST_F(PhysicsSimulationTest, WithoutABuiltWorldTheReportIsZeroesAndNothingIsBuilt) {
        Simulation().SetPaused(true);
        const auto expectEmpty = [] {
            const PhysicsSimulationReport report = Simulation().MakeReport();
            EXPECT_FALSE(report.built);
            EXPECT_TRUE(report.paused);
            EXPECT_EQ(report.bodies, 0);
            EXPECT_EQ(report.awakeBodies, 0);
            EXPECT_EQ(report.contacts, 0);
            EXPECT_EQ(report.stepMs, 0.0f);
            EXPECT_EQ(report.steps, 0u);
        };
        expectEmpty();

        ASSERT_NO_FATAL_FAILURE(LoadPile());
        expectEmpty();
        EXPECT_EQ(World().index1, 0);
    }

    TEST_F(PhysicsSimulationTest, APausedPassAndAReportAllocateNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadPile());
        Step(kWarmedSteps);
        Simulation().SetPaused(true);
        Step(kWarmedSteps);
        const Box2dMemoryStats before = Box2dRuntime::GetMemoryStats();

        ExpectNoAllocations([&] {
            for (int step = 0; step < kWarmedSteps; ++step) {
                Step();
                EXPECT_TRUE(Simulation().MakeReport().built);
            }
        });

        EXPECT_EQ(Box2dRuntime::GetMemoryStats().allocatedBlocks, before.allocatedBlocks);
    }

}  // namespace BECore::Tests
