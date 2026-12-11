// The pause, the single step and the report of the physics over a 3D scene (Physics/PhysicsSimulation), as PhysicsSimulationTest has them for 2D

#include <BECore/Edit/PlaySession.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/PhysicsSimulation.h>
#include <bit>
#include <cstdint>

namespace BECore::Tests {

    namespace {

        constexpr int kComparedSteps = 2 * kStepsPerSecond;
        constexpr int kWarmedSteps = 8;

        /// The switch of the process and the play session are put back after every case
        class PhysicsSimulation3DTest : public PhysicsScene3DTest {
        protected:
            void SetUp() override {
                PhysicsScene3DTest::SetUp();
                Simulation().SetPaused(false);
            }

            void TearDown() override {
                Simulation().SetPaused(false);
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                PhysicsScene3DTest::TearDown();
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
                ASSERT_NO_FATAL_FAILURE(LoadActive(Format("{}{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 1.0f), ContactBall3D("Second", 0.4f, 2.2f))));
            }

            /// The bits of where the steps put the two balls
            Array<uint32_t, 14> BallBits() const {
                Array<uint32_t, 14> bits{};
                size_t at = 0;
                for (const char* const name : {"Ball", "Second"}) {
                    const TransformComponent& transform = Component<TransformComponent>(name);
                    const Vec3 position = transform.GetPosition();
                    const Quat rotation = transform.GetRotation();
                    for (const float value : {position.x, position.y, position.z, rotation.x, rotation.y, rotation.z, rotation.w}) {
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

    TEST_F(PhysicsSimulation3DTest, APausedWorldDoesNotMoveOverSimulationPasses) {
        ASSERT_NO_FATAL_FAILURE(LoadPile());
        Step(kWarmedSteps);
        const Array<uint32_t, 14> before = BallBits();
        const uint64_t steps = Physics3D().GetStepCount();

        Simulation().SetPaused(true);
        Step(kWarmedSteps);

        EXPECT_EQ(BallBits(), before);
        EXPECT_EQ(Physics3D().GetStepCount(), steps);

        Simulation().SetPaused(false);
        Step();
        EXPECT_NE(BallBits(), before);
    }

    TEST_F(PhysicsSimulation3DTest, SingleStepsGiveTheBitsOfAsManySimulationPasses) {
        ASSERT_NO_FATAL_FAILURE(LoadPile());
        Step(kComparedSteps);
        const Array<uint32_t, 14> passed = BallBits();

        ASSERT_NO_FATAL_FAILURE(LoadPile());
        Simulation().SetPaused(true);
        for (int step = 0; step < kComparedSteps; ++step) {
            ASSERT_TRUE(Simulation().StepOnce().has_value()) << step;
        }

        EXPECT_EQ(BallBits(), passed);
        EXPECT_EQ(Physics3D().GetStepCount(), static_cast<uint64_t>(kComparedSteps));
    }

    TEST_F(PhysicsSimulation3DTest, AStepIsRefusedWhileEditingFirstAndWhileNotPausedNext) {
        ASSERT_NO_FATAL_FAILURE(LoadPile());
        CoreManager::GetPlaySession().BeginEditing();
        ExpectRefused(PhysicsStepRefusal::NotPlaying);

        CoreManager::GetPlaySession().Reset();
        ExpectRefused(PhysicsStepRefusal::NotPaused);
        EXPECT_FALSE(Physics3D().IsBuilt());

        Simulation().SetPaused(true);
        EXPECT_TRUE(Simulation().CheckStep().has_value());
    }

    TEST_F(PhysicsSimulation3DTest, AStepNeedsAnActiveSceneWithAnEnabledWorld) {
        Simulation().SetPaused(true);
        ExpectRefused(PhysicsStepRefusal::NoWorld);

        ASSERT_NO_FATAL_FAILURE(LoadActive(ContactBall3D("Ball", 0.0f, 1.0f)));
        ExpectRefused(PhysicsStepRefusal::NoWorld);

        ASSERT_NO_FATAL_FAILURE(LoadPile());
        Component<PhysicsWorld3DComponent>("World3D").SetEnabled(false);
        ExpectRefused(PhysicsStepRefusal::NoWorld);
    }

    TEST_F(PhysicsSimulation3DTest, TheReportCountsTheBuiltWorldOfTheActiveScene) {
        ASSERT_NO_FATAL_FAILURE(LoadActive(Format("{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 3.0f))));
        Step(kWarmedSteps);

        PhysicsSimulationReport report = Simulation().MakeReport();
        EXPECT_TRUE(report.built);
        EXPECT_FALSE(report.paused);
        EXPECT_EQ(report.bodies, 2);
        EXPECT_EQ(report.awakeBodies, 1);
        EXPECT_EQ(report.contacts, 0);
        EXPECT_EQ(report.steps, static_cast<uint64_t>(kWarmedSteps));
        EXPECT_GT(report.stepMs, 0.0f);

        Step(kSettleSteps);
        report = Simulation().MakeReport();
        EXPECT_EQ(report.contacts, 1);
        EXPECT_EQ(report.awakeBodies, 0);
    }

    TEST_F(PhysicsSimulation3DTest, ASensorIsNoContactOfTheReport) {
        ASSERT_NO_FATAL_FAILURE(LoadActive(Format("{}{}{}", kWorld3D, ContactBall3D("Zone", 0.0f, 0.0f, "sensor=\"true\"", "bodyType=\"Static\""), ContactBall3D("Ball", 0.0f, 0.0f))));
        Step();

        const PhysicsSimulationReport report = Simulation().MakeReport();
        EXPECT_EQ(Physics3D().GetContacts(PhysicsContactKind::SensorBegin).size(), 1u);
        EXPECT_EQ(report.contacts, 0);
    }

    TEST_F(PhysicsSimulation3DTest, WithoutABuiltWorldTheReportIsZeroesAndNothingIsBuilt) {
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
        EXPECT_FALSE(Physics3D().IsBuilt());
    }

    TEST_F(PhysicsSimulation3DTest, ASceneWithBothWorldComponentsReportsAndStepsTheTwoDWorld) {
        ASSERT_NO_FATAL_FAILURE(LoadActive(Format("{}{}{}{}", kWorld, kWorld3D, kFloor, kBall)));
        Simulation().SetPaused(true);

        ASSERT_TRUE(Simulation().StepOnce().has_value());

        EXPECT_EQ(Physics().GetStepCount(), 1u);
        EXPECT_EQ(Physics3D().GetStepCount(), 0u);
        EXPECT_FALSE(Physics3D().IsBuilt());
        const PhysicsSimulationReport report = Simulation().MakeReport();
        EXPECT_TRUE(report.built);
        EXPECT_EQ(report.steps, 1u);
        EXPECT_EQ(report.bodies, 2);
    }

    TEST_F(PhysicsSimulation3DTest, APausedPassAndAReportAllocateNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadPile());
        Step(kWarmedSteps);
        Simulation().SetPaused(true);
        Step(kWarmedSteps);

        ExpectNoAllocations([&] {
            for (int step = 0; step < kWarmedSteps; ++step) {
                Step();
                EXPECT_TRUE(Simulation().MakeReport().built);
            }
        });
    }

}  // namespace BECore::Tests
