// The pause of the physics apart from the game, the single step under it and the report of the world (Physics/PhysicsSimulation), over a 2D and a 3D scene

#include <BECore/Edit/PlaySession.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Physics/Box2dRuntime.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/PhysicsSimulation.h>
#include <bit>
#include <cstdint>

namespace BECore::Tests {

    namespace {

        constexpr int kComparedSteps = 2 * kStepsPerSecond;
        constexpr int kWarmedSteps = 8;

        /// What the cases of both dimensions ask of a 2D scene
        class TwoD : public PhysicsSceneTest {
        public:
            static constexpr const char* kName = "TwoD";
            static constexpr bool kMeasuresStepTime = false;
            static constexpr bool kCountsMemoryBlocks = true;

        protected:
            static constexpr size_t kBallWords = 8;

            static uint64_t MemoryBlocks() {
                return Box2dRuntime::GetMemoryStats().allocatedBlocks;
            }

            /// Two balls above a floor, one off the centre of the other, so that they hit and turn
            static String PileNodes() {
                return Format("{}{}{}{}", kWorld, kFloor, kBall, BallNode("Second", 395.0f, 20.0f));
            }

            static String LoneBallNodes() {
                return String(kBall);
            }

            static String ReportNodes() {
                return Format("{}{}{}", kWorld, kFloor, kBall);
            }

            /// The bits of where the steps put the two balls
            Array<uint32_t, kBallWords> BallBits() const {
                Array<uint32_t, kBallWords> bits{};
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

            uint64_t StepCount() const {
                return Physics().GetStepCount();
            }

            void ExpectNoWorldBuilt() const {
                EXPECT_EQ(World().index1, 0);
            }

            void DisableWorld() const {
                Component<PhysicsWorld2DComponent>("World").SetEnabled(false);
            }
        };

        /// What the cases of both dimensions ask of a 3D scene
        class ThreeD : public PhysicsScene3DTest {
        public:
            static constexpr const char* kName = "ThreeD";
            static constexpr bool kMeasuresStepTime = true;
            static constexpr bool kCountsMemoryBlocks = false;

        protected:
            static constexpr size_t kBallWords = 14;

            /// Two balls above a floor, one off the centre of the other, so that they hit and turn
            static String PileNodes() {
                return Format("{}{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 1.0f), ContactBall3D("Second", 0.4f, 2.2f));
            }

            static String LoneBallNodes() {
                return ContactBall3D("Ball", 0.0f, 1.0f);
            }

            static String ReportNodes() {
                return Format("{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 3.0f));
            }

            /// The bits of where the steps put the two balls
            Array<uint32_t, kBallWords> BallBits() const {
                Array<uint32_t, kBallWords> bits{};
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

            uint64_t StepCount() const {
                return Physics3D().GetStepCount();
            }

            void ExpectNoWorldBuilt() const {
                EXPECT_FALSE(Physics3D().IsBuilt());
            }

            void DisableWorld() const {
                Component<PhysicsWorld3DComponent>("World3D").SetEnabled(false);
            }
        };

        /// The switch of the process and the play session are put back after every case
        template <typename TDimension>
        class PhysicsSimulationTest : public TDimension {
        protected:
            void SetUp() override {
                TDimension::SetUp();
                Simulation().SetPaused(false);
            }

            void TearDown() override {
                Simulation().SetPaused(false);
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                TDimension::TearDown();
            }

            static PhysicsSimulation& Simulation() {
                return PhysicsSimulation::GetInstance();
            }

            /// The scene, made the one the single step and the report look at
            void LoadActive(StringView nodes) {
                ASSERT_NO_FATAL_FAILURE(this->Load(nodes));
                EngineEnvironment::UseSceneManager(this->_manager);
            }

            void LoadPile() {
                ASSERT_NO_FATAL_FAILURE(LoadActive(TDimension::PileNodes()));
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

        struct DimensionNames {
            template <typename TDimension>
            static std::string GetName(int /*index*/) {  //-NoStd: the signature gtest calls
                return TDimension::kName;
            }
        };

        using Dimensions = ::testing::Types<TwoD, ThreeD>;
        TYPED_TEST_SUITE(PhysicsSimulationTest, Dimensions, DimensionNames);

        /// The cases only one dimension has
        class PhysicsSimulation2DTest : public PhysicsSimulationTest<TwoD> {};
        class PhysicsSimulation3DTest : public PhysicsSimulationTest<ThreeD> {};

    }  // namespace

    TYPED_TEST(PhysicsSimulationTest, APausedWorldDoesNotMoveOverSimulationPasses) {
        ASSERT_NO_FATAL_FAILURE(this->LoadPile());
        this->Step(kWarmedSteps);
        const auto before = this->BallBits();
        const uint64_t steps = this->StepCount();

        this->Simulation().SetPaused(true);
        this->Step(kWarmedSteps);

        EXPECT_EQ(this->BallBits(), before);
        EXPECT_EQ(this->StepCount(), steps);

        this->Simulation().SetPaused(false);
        this->Step();
        EXPECT_NE(this->BallBits(), before);
    }

    TYPED_TEST(PhysicsSimulationTest, SingleStepsGiveTheBitsOfAsManySimulationPasses) {
        ASSERT_NO_FATAL_FAILURE(this->LoadPile());
        this->Step(kComparedSteps);
        const auto passed = this->BallBits();

        ASSERT_NO_FATAL_FAILURE(this->LoadPile());
        this->Simulation().SetPaused(true);
        for (int step = 0; step < kComparedSteps; ++step) {
            ASSERT_TRUE(this->Simulation().StepOnce().has_value()) << step;
        }

        EXPECT_EQ(this->BallBits(), passed);
        EXPECT_EQ(this->StepCount(), static_cast<uint64_t>(kComparedSteps));
    }

    TYPED_TEST(PhysicsSimulationTest, AStepIsRefusedWhileEditingFirstAndWhileNotPausedNext) {
        ASSERT_NO_FATAL_FAILURE(this->LoadPile());
        CoreManager::GetPlaySession().BeginEditing();
        this->ExpectRefused(PhysicsStepRefusal::NotPlaying);

        CoreManager::GetPlaySession().Reset();
        this->ExpectRefused(PhysicsStepRefusal::NotPaused);
        this->ExpectNoWorldBuilt();

        this->Simulation().SetPaused(true);
        EXPECT_TRUE(this->Simulation().CheckStep().has_value());
    }

    TYPED_TEST(PhysicsSimulationTest, AStepNeedsAnActiveSceneWithAnEnabledWorld) {
        this->Simulation().SetPaused(true);
        this->ExpectRefused(PhysicsStepRefusal::NoWorld);

        ASSERT_NO_FATAL_FAILURE(this->LoadActive(TypeParam::LoneBallNodes()));
        this->ExpectRefused(PhysicsStepRefusal::NoWorld);

        ASSERT_NO_FATAL_FAILURE(this->LoadPile());
        this->DisableWorld();
        this->ExpectRefused(PhysicsStepRefusal::NoWorld);
    }

    TEST_F(PhysicsSimulation2DTest, AStepAnswersNoWorldWhenBox2dHasNoPlaceForOne) {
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

    TYPED_TEST(PhysicsSimulationTest, TheReportCountsTheBuiltWorldOfTheActiveScene) {
        ASSERT_NO_FATAL_FAILURE(this->LoadActive(TypeParam::ReportNodes()));
        this->Step(kWarmedSteps);

        PhysicsSimulationReport report = this->Simulation().MakeReport();
        EXPECT_TRUE(report.built);
        EXPECT_FALSE(report.paused);
        EXPECT_EQ(report.bodies, 2);
        EXPECT_EQ(report.awakeBodies, 1);
        EXPECT_EQ(report.contacts, 0);
        EXPECT_EQ(report.steps, static_cast<uint64_t>(kWarmedSteps));
        if constexpr (TypeParam::kMeasuresStepTime) {
            EXPECT_GT(report.stepMs, 0.0f);
        }

        this->Step(kSettleSteps);
        report = this->Simulation().MakeReport();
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

    TYPED_TEST(PhysicsSimulationTest, WithoutABuiltWorldTheReportIsZeroesAndNothingIsBuilt) {
        this->Simulation().SetPaused(true);
        const auto expectEmpty = [this] {
            const PhysicsSimulationReport report = this->Simulation().MakeReport();
            EXPECT_FALSE(report.built);
            EXPECT_TRUE(report.paused);
            EXPECT_EQ(report.bodies, 0);
            EXPECT_EQ(report.awakeBodies, 0);
            EXPECT_EQ(report.contacts, 0);
            EXPECT_EQ(report.stepMs, 0.0f);
            EXPECT_EQ(report.steps, 0u);
        };
        expectEmpty();

        ASSERT_NO_FATAL_FAILURE(this->LoadPile());
        expectEmpty();
        this->ExpectNoWorldBuilt();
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

    TYPED_TEST(PhysicsSimulationTest, APausedPassAndAReportAllocateNothing) {
        ASSERT_NO_FATAL_FAILURE(this->LoadPile());
        this->Step(kWarmedSteps);
        this->Simulation().SetPaused(true);
        this->Step(kWarmedSteps);
        [[maybe_unused]] uint64_t blocks = 0;
        if constexpr (TypeParam::kCountsMemoryBlocks) {
            blocks = TypeParam::MemoryBlocks();
        }

        ExpectNoAllocations([&] {
            for (int step = 0; step < kWarmedSteps; ++step) {
                this->Step();
                EXPECT_TRUE(this->Simulation().MakeReport().built);
            }
        });

        if constexpr (TypeParam::kCountsMemoryBlocks) {
            EXPECT_EQ(TypeParam::MemoryBlocks(), blocks);
        }
    }

}  // namespace BECore::Tests
