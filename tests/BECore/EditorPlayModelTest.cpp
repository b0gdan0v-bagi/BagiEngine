#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPlayCommands.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr double kHalfSpeed = 0.5;

    }  // namespace

    TEST(EditorPlayModelTest, WhileEditingTheGameIsStoppedAndNoButtonOfARunningGameCanBePressed) {
        EditorPlayModel model;
        for (const bool paused : {false, true}) {
            model.Sync(true, paused, Time::kNormalTimeScale);
            EXPECT_EQ(model.GetState(), EditorPlayState::Stopped) << "a pause held while editing is no pause of a game";
            EXPECT_FALSE(model.CanPause());
            EXPECT_FALSE(model.CanStep());
            EXPECT_FALSE(model.CanSetSpeed());
        }
    }

    TEST(EditorPlayModelTest, ARunningGameCanBePausedAndOnlyAPausedOneStepped) {
        EditorPlayModel model;
        model.Sync(false, false, kHalfSpeed);
        EXPECT_EQ(model.GetState(), EditorPlayState::Playing);
        EXPECT_DOUBLE_EQ(model.GetTimeScale(), kHalfSpeed);
        EXPECT_TRUE(model.CanPause());
        EXPECT_FALSE(model.CanStep());
        EXPECT_TRUE(model.CanSetSpeed());

        model.Sync(false, true, kHalfSpeed);
        EXPECT_EQ(model.GetState(), EditorPlayState::Paused);
        EXPECT_TRUE(model.CanPause());
        EXPECT_TRUE(model.CanStep());
        EXPECT_TRUE(model.CanSetSpeed());

        model.Sync(true, false, Time::kNormalTimeScale);
        EXPECT_EQ(model.GetState(), EditorPlayState::Stopped) << "nothing of the Play is remembered";
    }

    /// The `play.*` commands over the engine's own session, pause and clock
    class EditorPlayCommandsTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            Session().BeginEditing();
        }

        void TearDown() override {
            CoreManager::GetControlService().SetManualClock(false);
            Session().Stop();
            Session().Reset();
            CoreManager::GetScriptStore().Clear(ScriptStoreSide::Person);
            CoreManager::GetScriptStore().Clear(ScriptStoreSide::Test);
            CoreManager::GetPause().SetPaused(false);
            CoreManager::GetTime().SetTimeScale(Time::kNormalTimeScale);
        }

        static PlaySession& Session() {
            return CoreManager::GetPlaySession();
        }

        static void Run(PoolString id, StringView argument = {}) {
            EXPECT_TRUE(RunEditorPlayCommand(id, argument)) << id.CStr();
        }

        static void StartPlay() {
            Run(EditorCommandIds::kPlayPlay);
            Session().ApplyRequests(RunMode::Editor);
        }

        /// Runs @p command inside a request of a control client, as `editor_command` runs a command
        static void AsClient(FunctionRef<void()> command) {
            ControlService& service = CoreManager::GetControlService();
            service.RegisterHandler("test_command", [command](ControlCall& call) {
                command();
                call.ReplyEmpty();
            });
            bool answered = false;
            service.Post(MakeRequestText(1, "test_command"), [&answered](const String&) { answered = true; }, service.OpenLocalClient("agent"));
            service.Drain();
            service.UnregisterHandler("test_command");
            EXPECT_TRUE(answered);
        }
    };

    TEST_F(EditorPlayCommandsTest, PlayRequestsAPlayWhileEditingAndAStopWhilePlaying) {
        Run(EditorCommandIds::kPlayPlay);
        EXPECT_TRUE(Session().IsEditing()) << "a widget only asks";
        Session().ApplyRequests(RunMode::Editor);
        EXPECT_FALSE(Session().IsEditing());
        EXPECT_EQ(ReadEditorPlayModel().GetState(), EditorPlayState::Playing);
        EXPECT_TRUE(Session().IsSaveBlocked()) << "the editor asked for this Play";

        Run(EditorCommandIds::kPlayPlay);
        EXPECT_FALSE(Session().IsEditing());
        Session().ApplyRequests(RunMode::Editor);
        EXPECT_TRUE(Session().IsEditing());
    }

    TEST_F(EditorPlayCommandsTest, PauseStepAndSpeedDoNothingWhileEditing) {
        Run(EditorCommandIds::kPlayPause);
        EXPECT_FALSE(CoreManager::GetPause().IsPaused());
        CoreManager::GetPause().SetPaused(true);
        Run(EditorCommandIds::kPlayPause);
        Run(EditorCommandIds::kPlayStep);
        Run(EditorCommandIds::kPlayTimeScale, "2");
        EXPECT_TRUE(CoreManager::GetPause().IsPaused());
        EXPECT_EQ(CoreManager::GetPause().GetPendingSteps(), 0u);
        EXPECT_DOUBLE_EQ(CoreManager::GetTime().GetTimeScale(), Time::kNormalTimeScale);
    }

    TEST_F(EditorPlayCommandsTest, PauseTogglesARunningGameAndAStepNeedsThePause) {
        StartPlay();
        Run(EditorCommandIds::kPlayStep);
        EXPECT_EQ(CoreManager::GetPause().GetPendingSteps(), 0u);

        Run(EditorCommandIds::kPlayPause);
        EXPECT_TRUE(CoreManager::GetPause().IsPaused());
        Run(EditorCommandIds::kPlayStep);
        Run(EditorCommandIds::kPlayStep);
        EXPECT_EQ(CoreManager::GetPause().GetPendingSteps(), 2u);

        Run(EditorCommandIds::kPlayPause);
        EXPECT_FALSE(CoreManager::GetPause().IsPaused());
    }

    TEST_F(EditorPlayCommandsTest, ThePauseOfAManualClockIsNotLifted) {
        StartPlay();
        CoreManager::GetControlService().SetManualClock(true);
        CoreManager::GetPause().SetPaused(true);
        Run(EditorCommandIds::kPlayPause);
        EXPECT_TRUE(CoreManager::GetPause().IsPaused());
    }

    TEST_F(EditorPlayCommandsTest, TheSpeedIsTheNumberOfTheArgumentAndAnythingElseChangesNothing) {
        StartPlay();
        Run(EditorCommandIds::kPlayTimeScale, "0.5");
        EXPECT_DOUBLE_EQ(CoreManager::GetTime().GetTimeScale(), kHalfSpeed);
        for (const StringView argument : {"", "fast", "2x", "0", "-1", "1000", "nan", "inf"}) {
            Run(EditorCommandIds::kPlayTimeScale, argument);
            EXPECT_DOUBLE_EQ(CoreManager::GetTime().GetTimeScale(), kHalfSpeed) << "'" << String(argument).c_str() << "'";
        }
    }

    TEST_F(EditorPlayCommandsTest, ClearSavesEmptiesTheScriptStoreWhileEditingAndWhilePlaying) {
        ScriptStore& store = CoreManager::GetScriptStore();
        ASSERT_TRUE(store.Set("best", 1.0));
        Run(EditorCommandIds::kPlayClearSaves);
        EXPECT_EQ(store.Get("best"), nullptr);

        StartPlay();
        ASSERT_TRUE(store.Set("best", 2.0));
        Run(EditorCommandIds::kPlayClearSaves);
        EXPECT_EQ(store.Get("best"), nullptr);
    }

    TEST_F(EditorPlayCommandsTest, AClientPlaysOnTheTestValuesAndClearsThoseAlone) {
        ScriptStore& store = CoreManager::GetScriptStore();
        ASSERT_TRUE(store.Set("best", 1.0));

        AsClient([] { StartPlay(); });
        EXPECT_EQ(store.GetSide(), ScriptStoreSide::Test);
        ASSERT_TRUE(store.Set("best", 2.0));
        Session().Stop();

        AsClient([] { Run(EditorCommandIds::kPlayClearSaves); });
        EXPECT_NE(store.Get("best"), nullptr);
        store.UseSide(ScriptStoreSide::Test);
        EXPECT_EQ(store.Get("best"), nullptr);
        store.UseSide(ScriptStoreSide::Person);

        StartPlay();
        EXPECT_EQ(store.GetSide(), ScriptStoreSide::Person) << "the person's Play after a client's";
    }

    TEST_F(EditorPlayCommandsTest, ASwitchOfTheRunModeByAClientPlaysOnTheTestValues) {
        AsClient([] { PlayOnTestValuesBeforeClientModeSwitch(); });
        Session().ApplyRequests(RunMode::Play);

        EXPECT_FALSE(Session().IsEditing());
        EXPECT_EQ(CoreManager::GetScriptStore().GetSide(), ScriptStoreSide::Test);
    }

    TEST_F(EditorPlayCommandsTest, AnotherCommandIsNotOneOfThese) {
        EXPECT_FALSE(RunEditorPlayCommand(EditorCommandIds::kSceneSave, {}));
        Session().ApplyRequests(RunMode::Editor);
        EXPECT_TRUE(Session().IsEditing());
    }

}  // namespace BECore::Tests
