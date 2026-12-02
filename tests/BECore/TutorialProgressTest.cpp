// The progress of the tutorials (Tutorial/TutorialProgress.h): what a game's save carries, where a run resumes, which steps it passes over
// and what a damaged record does to a start.

#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Save/SaveGame.h>
#include <BECore/Save/SaveTestSupport.h>
#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/TutorialTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr SaveSchema kSchema{"TutorialGame", 1, 1};

        constexpr StringView kThreeSteps = R"(<step id="a" confirm="true"/><step id="b" confirm="true"/><step id="c" confirm="true"/>)";

        /// A library, its scripted game and a runner over a progress the case owns
        struct Session {
            Session(StringView steps, TutorialProgress& progress) : library(RequireTutorials(OneTutorial(steps))), runner(library, game, progress, game.strings) {}

            /// The id of the current step, empty when idle
            [[nodiscard]] StringView Step() const {
                const TutorialStep* step = runner.GetStep();
                return step != nullptr ? step->id.ToStringView() : StringView{};
            }

            void Begin() {
                const auto started = runner.Start("t");
                ASSERT_TRUE(started.has_value()) << started.error().message.c_str();
            }

            /// The step becomes active and the player confirms it
            void Pass() {
                runner.Update();
                ASSERT_TRUE(runner.Confirm()) << String(Step()).c_str();
            }

            [[nodiscard]] Optional<TutorialStatus> Refusal(StringView id = "t") {
                const auto started = runner.Start(id);
                return started.has_value() ? Optional<TutorialStatus>{} : Optional<TutorialStatus>{started.error().status};
            }

            const TutorialLibrary library;
            ScriptedTutorialGame game{library};
            TutorialRunner runner;
        };

        const TutorialRecord& RecordOf(const TutorialProgress& progress, StringView id = "t") {
            static const TutorialRecord missing;
            const TutorialRecord* record = progress.Find(id);
            EXPECT_NE(record, nullptr) << String(id).c_str();
            return record != nullptr ? *record : missing;
        }

        /// A progress as a damaged or a newer save would hold it
        void LoadProgress(TutorialProgress& progress, StringView records) {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(Format("<progress><records>{}</records></progress>", records)));
            progress.Deserialize(reader);
            ASSERT_FALSE(reader.HasErrors()) << reader.GetErrors().front().errorMessage.c_str();
        }

    }  // namespace

    class TutorialProgressTest : public SaveFolderTest {};

    TEST_F(TutorialProgressTest, ASavedRunResumesAtItsStep) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));

        TutorialTestData::TutorialTestSave state;
        state.level = 3;
        {
            Session run(kThreeSteps, state.tutorials);
            ASSERT_NO_FATAL_FAILURE(run.Begin());
            ASSERT_NO_FATAL_FAILURE(run.Pass());
            run.runner.Update();
            EXPECT_EQ(run.Step(), "b");
        }
        const auto saved = service.Save("slot", kSchema, state);
        ASSERT_TRUE(saved.has_value()) << saved.error().detail.c_str();

        TutorialTestData::TutorialTestSave loaded;
        const auto info = service.Load("slot", kSchema, loaded);
        ASSERT_TRUE(info.has_value()) << info.error().detail.c_str();
        const TutorialRecord& record = RecordOf(loaded.tutorials);
        EXPECT_EQ(record.state, TutorialRecordState::InProgress);
        EXPECT_EQ(record.step, "b");
        EXPECT_EQ(record.seen, (Vector<String>{"a", "b"}));

        Session run(kThreeSteps, loaded.tutorials);
        ASSERT_NO_FATAL_FAILURE(run.Begin());
        EXPECT_EQ(run.Step(), "b") << "the resume step is shown although it was seen";
        EXPECT_EQ(run.runner.GetPhase(), TutorialPhase::Waiting);
    }

    TEST_F(TutorialProgressTest, ACompletedAndASkippedTutorialStartAgainOnlyByAReplay) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));

        TutorialTestData::TutorialTestSave state;
        {
            Session run(R"(<step id="a" confirm="true"/>)", state.tutorials);
            ASSERT_NO_FATAL_FAILURE(run.Begin());
            ASSERT_NO_FATAL_FAILURE(run.Pass());
            EXPECT_EQ(run.runner.GetPhase(), TutorialPhase::Idle);
        }
        EXPECT_EQ(RecordOf(state.tutorials).state, TutorialRecordState::Completed);
        EXPECT_TRUE(RecordOf(state.tutorials).step.empty());
        ASSERT_TRUE(service.Save("slot", kSchema, state).has_value());
        TutorialTestData::TutorialTestSave loaded;
        ASSERT_TRUE(service.Load("slot", kSchema, loaded).has_value());

        Session run(R"(<step id="a" confirm="true"/>)", loaded.tutorials);
        EXPECT_EQ(run.Refusal(), TutorialStatus::finished);
        EXPECT_EQ(run.runner.GetPhase(), TutorialPhase::Idle);

        ASSERT_TRUE(run.runner.Replay("t").has_value());
        EXPECT_EQ(run.Step(), "a") << "a replay shows what was seen before";
        EXPECT_TRUE(RecordOf(loaded.tutorials).seen.empty());
        ASSERT_TRUE(run.runner.Skip());
        EXPECT_EQ(RecordOf(loaded.tutorials).state, TutorialRecordState::Skipped);
        EXPECT_EQ(run.Refusal(), TutorialStatus::finished);
        ASSERT_TRUE(run.runner.Replay("t").has_value());
        EXPECT_EQ(run.Step(), "a");
    }

    TEST_F(TutorialProgressTest, ARefusedReplayForgetsNothing) {
        TutorialProgress progress;
        ASSERT_NO_FATAL_FAILURE(LoadProgress(progress, R"(<record tutorial="gone" state="Completed" step=""/>)"));
        Session run(kThreeSteps, progress);
        const auto unknown = run.runner.Replay("gone");
        ASSERT_FALSE(unknown.has_value());
        EXPECT_EQ(unknown.error().status, TutorialStatus::unknown_tutorial);
        EXPECT_NE(progress.Find("gone"), nullptr);

        ASSERT_NO_FATAL_FAILURE(run.Begin());
        ASSERT_NO_FATAL_FAILURE(run.Pass());
        const uint64_t version = progress.GetVersion();
        const auto busy = run.runner.Replay("t");
        ASSERT_FALSE(busy.has_value());
        EXPECT_EQ(busy.error().status, TutorialStatus::busy);
        EXPECT_EQ(progress.GetVersion(), version);
        EXPECT_EQ(RecordOf(progress).step, "b");
    }

    TEST_F(TutorialProgressTest, TheVersionGrowsWithEveryChangeAndOnlyThen) {
        TutorialProgress progress;
        Session run(kThreeSteps, progress);
        uint64_t last = progress.GetVersion();
        const auto changed = [&progress, &last] {
            const uint64_t now = progress.GetVersion();
            const bool grew = now > last;
            last = now;
            return grew;
        };
        ASSERT_NO_FATAL_FAILURE(run.Begin());
        EXPECT_TRUE(changed()) << "a new record";
        run.runner.Update();
        EXPECT_TRUE(changed()) << "a step was seen";
        run.runner.Update();
        run.runner.Stop();
        ASSERT_NO_FATAL_FAILURE(run.Begin());
        run.runner.Update();
        EXPECT_FALSE(changed()) << "an update, a stop and a resume at a seen step change nothing";
        ASSERT_TRUE(run.runner.Confirm());
        EXPECT_TRUE(changed()) << "another step";
        ASSERT_TRUE(run.runner.Skip());
        EXPECT_TRUE(changed()) << "skipped";
        EXPECT_FALSE(progress.Forget("other"));
        EXPECT_FALSE(changed());
        EXPECT_TRUE(progress.Forget("t"));
        EXPECT_TRUE(changed());
        progress.Clear();
        EXPECT_FALSE(changed()) << "there was nothing to clear";
    }

    TEST_F(TutorialProgressTest, SeenStepsArePassedOverWhenTheResumeStepIsGone) {
        TutorialProgress progress;
        {
            Session run(R"(<step id="a" confirm="true"/><step id="r" confirm="true" repeat="true"/><step id="b" confirm="true"/>)", progress);
            ASSERT_NO_FATAL_FAILURE(run.Begin());
            ASSERT_NO_FATAL_FAILURE(run.Pass());
            ASSERT_NO_FATAL_FAILURE(run.Pass());
            run.runner.Update();
            run.runner.Stop();
        }
        // A newer content: the step the run stopped at is gone
        Session run(R"(<step id="a" confirm="true"/><step id="r" confirm="true" repeat="true"/><step id="c" confirm="true"/>)", progress);
        ASSERT_NO_FATAL_FAILURE(run.Begin());
        EXPECT_EQ(run.Step(), "r") << "the first step is passed over, a repeated one is not";
        ASSERT_NO_FATAL_FAILURE(run.Pass());
        EXPECT_EQ(run.Step(), "c");
        EXPECT_EQ(RecordOf(progress).seen, (Vector<String>{"a", "r", "b"})) << "a step the content lost stays known";
    }

    TEST_F(TutorialProgressTest, ARunOfSeenStepsOnlyIsCompletedByTheStart) {
        TutorialProgress progress;
        ASSERT_NO_FATAL_FAILURE(LoadProgress(progress, R"(<record tutorial="t" state="InProgress" step="gone"><seen><id value="a"/><id value="b"/></seen></record>)"));
        Session run(R"(<step id="a" confirm="true"/><step id="b" confirm="true"/>)", progress);
        const uint64_t version = run.runner.GetVersion();
        ASSERT_NO_FATAL_FAILURE(run.Begin());
        EXPECT_EQ(run.runner.GetPhase(), TutorialPhase::Idle);
        EXPECT_GT(run.runner.GetVersion(), version);
        EXPECT_EQ(RecordOf(progress).state, TutorialRecordState::Completed);
    }

    TEST_F(TutorialProgressTest, ARetryBranchShowsAStepAgain) {
        constexpr StringView kRetry =
            R"(<step id="a" confirm="true"/><step id="b" confirm="true"><branches><branch to="a"><when expr="view.melds == 0"/></branch></branches></step><step id="c" confirm="true"/>)";
        TutorialProgress progress;
        {
            Session run(kRetry, progress);
            ASSERT_NO_FATAL_FAILURE(run.Begin());
            ASSERT_NO_FATAL_FAILURE(run.Pass());
            ASSERT_NO_FATAL_FAILURE(run.Pass());
            EXPECT_EQ(run.Step(), "a") << "the run that saw a step comes back to it";
            ASSERT_NO_FATAL_FAILURE(run.Pass());
            run.runner.Stop();
        }
        Session run(kRetry, progress);
        ASSERT_NO_FATAL_FAILURE(run.Begin());
        EXPECT_EQ(run.Step(), "b");
        ASSERT_NO_FATAL_FAILURE(run.Pass());
        EXPECT_EQ(run.Step(), "b") << "the branch leads to a, which this run passes over the first time";
        ASSERT_NO_FATAL_FAILURE(run.Pass());
        EXPECT_EQ(run.Step(), "a") << "and shows when it comes back";
        ASSERT_NO_FATAL_FAILURE(run.Pass());
        run.game.view.melds = 1;
        ASSERT_NO_FATAL_FAILURE(run.Pass());
        EXPECT_EQ(run.Step(), "c");
    }

    TEST_F(TutorialProgressTest, ADamagedRecordDoesNotBreakAStart) {
        TutorialProgress progress;
        ASSERT_NO_FATAL_FAILURE(LoadProgress(progress, R"(
            <record tutorial="" state="Completed" step=""/>
            <record tutorial="future" state="InProgress" step="x"><seen><id value="x"/></seen></record>
            <record tutorial="t" state="InProgress" step="nowhere"><seen><id value=""/><id value="a"/><id value="a"/><id value="no such step"/></seen></record>
            <record tutorial="t" state="Completed" step=""/>)"));
        Session run(kThreeSteps, progress);
        ASSERT_NO_FATAL_FAILURE(run.Begin());
        EXPECT_EQ(run.Step(), "b") << "the first record of the id counts";
        ASSERT_NO_FATAL_FAILURE(run.Pass());
        ASSERT_TRUE(run.runner.Skip());
        ASSERT_TRUE(run.runner.Replay("t").has_value()) << "no second record answers for a forgotten one";
        EXPECT_EQ(run.Step(), "a");
        ASSERT_NE(progress.Find("future"), nullptr);
        EXPECT_EQ(progress.Find("future")->step, "x");
        EXPECT_NE(progress.Find(""), nullptr);
    }

}  // namespace BECore::Tests
