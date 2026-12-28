// The control methods physics_pause and physics_step (Physics/PhysicsSimulationControl)

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Physics/PhysicsSimulation.h>
#include <Physics/PhysicsSimulationControl.h>

namespace BECore::Tests {

    namespace {

        /// A ControlService of its own over a scene with a falling ball; the switch of the process and the play session are put back
        class PhysicsSimulationControlTest : public PhysicsSceneTest {
        protected:
            void SetUp() override {
                PhysicsSceneTest::SetUp();
                PhysicsSimulation::GetInstance().SetPaused(false);
                RegisterPhysicsSimulationControl(service);
            }

            void TearDown() override {
                PhysicsSimulation::GetInstance().SetPaused(false);
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                PhysicsSceneTest::TearDown();
            }

            void LoadActive(StringView nodes) {
                ASSERT_NO_FATAL_FAILURE(Load(nodes));
                EngineEnvironment::UseSceneManager(_manager);
            }

            /// The answer's `result`, or a view that is not valid with the error code in @c lastError
            JsonView Call(StringView method, StringView paramsText = {}) {
                reply = CallControlText(service, 1, method, paramsText);
                lastError = reply.Text().empty() ? String("no answer") : reply.ErrorCode();
                return reply.Result();
            }

            ControlService service;
            ControlReply reply;
            String lastError;
        };

    }  // namespace

    TEST_F(PhysicsSimulationControlTest, ACallWithoutParamsReadsAndOneWithPausedSets) {
        ASSERT_NO_FATAL_FAILURE(LoadActive(Format("{}{}", kWorld, kBall)));
        Step();

        JsonView answer = Call("physics_pause");
        ASSERT_TRUE(answer.IsObject()) << lastError.c_str();
        EXPECT_EQ(BoolOf(answer, "paused"), Optional<bool>(false));
        EXPECT_EQ(BoolOf(answer, "built"), Optional<bool>(true));
        EXPECT_EQ(IntOf(answer, "bodies"), Optional<int64_t>(1));
        EXPECT_EQ(IntOf(answer, "awakeBodies"), Optional<int64_t>(1));
        EXPECT_EQ(IntOf(answer, "contacts"), Optional<int64_t>(0));
        EXPECT_EQ(IntOf(answer, "steps"), Optional<int64_t>(1));
        EXPECT_TRUE(MemberOf(answer, "stepMs").IsNumber());

        answer = Call("physics_pause", R"({"paused":true})");
        ASSERT_TRUE(answer.IsObject()) << lastError.c_str();
        EXPECT_EQ(BoolOf(answer, "paused"), Optional<bool>(true));
        EXPECT_TRUE(PhysicsSimulation::GetInstance().IsPaused());
    }

    TEST_F(PhysicsSimulationControlTest, APausedThatIsNoBooleanIsRefusedAndChangesNothing) {
        for (const char* params : {R"({"paused":1})", R"({"paused":"true"})"}) {
            EXPECT_FALSE(Call("physics_pause", params).IsValid()) << params;
            EXPECT_EQ(lastError, "invalid_params") << params;
            EXPECT_FALSE(PhysicsSimulation::GetInstance().IsPaused()) << params;
        }
    }

    TEST_F(PhysicsSimulationControlTest, ANullPausedChangesNothingAndAnswers) {
        ASSERT_TRUE(Call("physics_pause", R"({"paused":true})").IsObject()) << lastError.c_str();
        const JsonView answer = Call("physics_pause", R"({"paused":null})");
        ASSERT_TRUE(answer.IsObject()) << lastError.c_str();
        EXPECT_EQ(BoolOf(answer, "paused"), Optional<bool>(true));
    }

    TEST_F(PhysicsSimulationControlTest, AStepMovesAFallingBodyOnceWithNoFrameOfTheGame) {
        ASSERT_NO_FATAL_FAILURE(LoadActive(Format("{}{}", kWorld, kBall)));
        PhysicsSimulation::GetInstance().SetPaused(true);
        const float start = PositionOf("Ball").y;

        const JsonView answer = Call("physics_step");

        ASSERT_TRUE(answer.IsObject()) << lastError.c_str();
        EXPECT_EQ(IntOf(answer, "steps"), Optional<int64_t>(1));
        const float stepped = PositionOf("Ball").y;
        EXPECT_GT(stepped, start);
        Step();
        EXPECT_EQ(PositionOf("Ball").y, stepped);
    }

    TEST_F(PhysicsSimulationControlTest, EachRefusalOfAStepHasItsCode) {
        ASSERT_NO_FATAL_FAILURE(LoadActive(kBall));

        CoreManager::GetPlaySession().BeginEditing();
        EXPECT_FALSE(Call("physics_step").IsValid());
        EXPECT_EQ(lastError, "not_playing");

        CoreManager::GetPlaySession().Reset();
        EXPECT_FALSE(Call("physics_step").IsValid());
        EXPECT_EQ(lastError, "not_paused");

        PhysicsSimulation::GetInstance().SetPaused(true);
        EXPECT_FALSE(Call("physics_step").IsValid());
        EXPECT_EQ(lastError, "no_world");
    }

}  // namespace BECore::Tests
