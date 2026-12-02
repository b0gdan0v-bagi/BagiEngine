// The runner of a tutorial (Tutorial/TutorialRunner.h) over a scripted game: how steps start and end, where they lead, what a missing
// object does and what a steady update costs.

#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/TutorialTestSupport.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A library, its scripted game and a runner over both
        struct Play {
            explicit Play(StringView xml) : library(RequireTutorials(xml)) {}

            /// The id of the current step, empty when idle
            [[nodiscard]] StringView Step() const {
                const TutorialStep* step = runner.GetStep();
                return step != nullptr ? step->id.ToStringView() : StringView{};
            }

            void ExpectAt(StringView step, TutorialPhase phase) const {
                EXPECT_EQ(Step(), step);
                EXPECT_EQ(runner.GetPhase(), phase);
            }

            /// From the first step, whatever an earlier run left
            void Restart() {
                runner.Stop();
                progress.Clear();
                Begin();
            }

            void Begin(StringView id = "t") {
                const auto started = runner.Start(id);
                ASSERT_TRUE(started.has_value()) << started.error().message.c_str();
            }

            const TutorialLibrary library;
            ScriptedTutorialGame game{library};
            TutorialProgress progress;
            TutorialRunner runner{library, game, progress, game.strings};
        };

        /// Two levels of which the scripted game fills the first alone
        constexpr StringView kTwoLevels = R"(<Tutorials>
            <context><level name="view" type="TutorialTestView"/><level name="other" type="TutorialTestView"/></context>
            <tutorials><tutorial id="t"><steps>
                <step id="slot" confirm="true"><when from="other.canPung"/></step>
                <step id="mixed" confirm="true"><when expr="view.turn + other.turn > 0"/></step>
                <step id="done"><done expr="other.turn == 0"/><branches><branch to="slot"><when expr="other.turn == 0"/></branch></branches></step>
                <step id="last" confirm="true"/>
            </steps></tutorial></tutorials></Tutorials>)";

    }  // namespace

    TEST(TutorialRunnerTest, AStepStartsAndEndsByItsConditions) {
        Play play(OneTutorial(R"(<step id="a"><when expr="view.turn > 0"/><done expr="view.discards > 0"/></step><step id="b" confirm="true"/>)"));
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
        EXPECT_EQ(play.runner.GetTutorial(), nullptr);

        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.ExpectAt("a", TutorialPhase::Waiting);
        const uint64_t waiting = play.runner.GetVersion();
        play.runner.Update();
        EXPECT_EQ(play.runner.GetVersion(), waiting) << "nothing changed";

        play.game.view.turn = 1;
        play.runner.Update();
        play.ExpectAt("a", TutorialPhase::Active);
        EXPECT_GT(play.runner.GetVersion(), waiting);
        play.runner.Update();
        play.ExpectAt("a", TutorialPhase::Active);

        play.game.view.discards = 1;
        play.runner.Update();
        play.ExpectAt("b", TutorialPhase::Waiting);
    }

    TEST(TutorialRunnerTest, OneUpdateMakesOneChangeOfPhase) {
        Play play(OneTutorial(R"(<step id="a" done="true"/><step id="b" done="true"/>)"));
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.runner.Update();
        play.ExpectAt("a", TutorialPhase::Active);
        play.runner.Update();
        play.ExpectAt("b", TutorialPhase::Waiting);
        play.runner.Update();
        const uint64_t active = play.runner.GetVersion();
        play.runner.Update();
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle) << "past the last step the tutorial is over";
        EXPECT_EQ(play.runner.GetStep(), nullptr);
        EXPECT_GT(play.runner.GetVersion(), active);
    }

    TEST(TutorialRunnerTest, ConfirmEndsOnlyAnActiveStepThatAllowsIt) {
        Play play(OneTutorial(R"(<step id="a" confirm="true"/><step id="b" done="false"/>)"));
        EXPECT_FALSE(play.runner.Confirm());
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        EXPECT_FALSE(play.runner.Confirm()) << "a waiting step";
        play.runner.Update();
        play.runner.Update();
        play.ExpectAt("a", TutorialPhase::Active);
        EXPECT_TRUE(play.runner.Confirm());
        play.ExpectAt("b", TutorialPhase::Waiting);
        play.runner.Update();
        EXPECT_FALSE(play.runner.Confirm()) << "a step without confirm";
        play.ExpectAt("b", TutorialPhase::Active);
    }

    TEST(TutorialRunnerTest, TheFirstBranchThatHoldsNamesTheNextStep) {
        Play play(OneTutorial(R"(
            <step id="a" confirm="true" next="d">
              <branches><branch to="c"><when expr="view.melds > 1"/></branch><branch to="b"><when expr="view.melds > 0"/></branch><branch to="end"><when expr="view.turn > 0"/></branch></branches>
            </step>
            <step id="b" confirm="true"/>
            <step id="c" confirm="true" next="end"/>
            <step id="d" confirm="true"/>)"));
        const auto leaveFirst = [&play](int32_t melds, int32_t turn) {
            play.game.view.melds = melds;
            play.game.view.turn = turn;
            play.Restart();
            play.runner.Update();
            EXPECT_TRUE(play.runner.Confirm());
        };
        leaveFirst(2, 0);
        EXPECT_EQ(play.Step(), "c") << "the first of two branches that hold";
        play.runner.Update();
        EXPECT_TRUE(play.runner.Confirm());
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle) << "next of c is the end";
        leaveFirst(1, 0);
        EXPECT_EQ(play.Step(), "b");
        play.runner.Update();
        EXPECT_TRUE(play.runner.Confirm());
        EXPECT_EQ(play.Step(), "c") << "no branch and no next: the step that follows";
        leaveFirst(0, 0);
        EXPECT_EQ(play.Step(), "d") << "no branch holds: next";
        leaveFirst(0, 1);
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle) << "a branch to the end";
    }

    TEST(TutorialRunnerTest, ABranchMayGoBack) {
        Play play(OneTutorial(R"(<step id="a" done="true"/><step id="b" done="true"><branches><branch to="a"><when expr="view.melds == 0"/></branch></branches></step>)"));
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        for (int32_t update = 0; update < 4; ++update) {
            play.runner.Update();
        }
        play.ExpectAt("a", TutorialPhase::Waiting);
        play.game.view.melds = 1;
        for (int32_t update = 0; update < 4; ++update) {
            play.runner.Update();
        }
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
    }

    TEST(TutorialRunnerTest, AConditionThatCannotBeReadIsFalse) {
        Play play(kTwoLevels);
        play.game.view.turn = 1;
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.runner.Update();
        play.ExpectAt("slot", TutorialPhase::Waiting);
        ASSERT_TRUE(play.runner.Advance());
        play.runner.Update();
        play.ExpectAt("mixed", TutorialPhase::Waiting);
        ASSERT_TRUE(play.runner.Advance());
        play.runner.Update();
        play.runner.Update();
        play.ExpectAt("done", TutorialPhase::Active);
        ASSERT_TRUE(play.runner.Advance());
        EXPECT_EQ(play.Step(), "last") << "a branch that cannot be read is not taken";

        // The same conditions once the level has its object
        play.game.context.Set(1, play.game.view);
        play.game.view.turn = 0;
        play.game.view.canPung = true;
        ASSERT_NO_FATAL_FAILURE(play.Restart());
        play.runner.Update();
        play.ExpectAt("slot", TutorialPhase::Active);
    }

    TEST(TutorialRunnerTest, WithoutAContextOnlyALiteralHolds) {
        Play play(OneTutorial(R"(<step id="a" confirm="true"/><step id="b" confirm="true"><when expr="view.turn == 0"/></step>)"));
        play.game.readable = false;
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.runner.Update();
        EXPECT_TRUE(play.runner.Confirm());
        play.runner.Update();
        play.ExpectAt("b", TutorialPhase::Waiting);
        play.game.readable = true;
        play.runner.Update();
        play.ExpectAt("b", TutorialPhase::Active);
    }

    TEST(TutorialRunnerTest, AdvanceEndsTheStepWhateverItWaitsFor) {
        Play play(OneTutorial(R"(
            <step id="a" when="false" done="false"><branches><branch to="c"><when expr="view.melds > 0"/></branch></branches></step>
            <step id="b" done="false"/>
            <step id="c" done="false"/>)"));
        EXPECT_FALSE(play.runner.Advance());
        play.game.view.melds = 1;
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        EXPECT_TRUE(play.runner.Advance()) << "a waiting step";
        play.ExpectAt("c", TutorialPhase::Waiting);
        play.runner.Update();
        EXPECT_TRUE(play.runner.Advance()) << "an active step";
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
        EXPECT_FALSE(play.runner.Advance());
    }

    TEST(TutorialRunnerTest, SkipAndStopEndTheRun) {
        Play play(OneTutorial(R"(<step id="a" confirm="true"/>)"));
        EXPECT_FALSE(play.runner.Skip());
        const uint64_t idle = play.runner.GetVersion();
        play.runner.Stop();
        EXPECT_EQ(play.runner.GetVersion(), idle);

        ASSERT_NO_FATAL_FAILURE(play.Begin());
        EXPECT_TRUE(play.runner.Skip());
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
        EXPECT_EQ(play.runner.GetTutorial(), nullptr);

        ASSERT_NO_FATAL_FAILURE(play.Restart());
        play.runner.Update();
        const uint64_t active = play.runner.GetVersion();
        play.runner.Stop();
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
        EXPECT_GT(play.runner.GetVersion(), active);
    }

    TEST(TutorialRunnerTest, StartRefusesAnUnknownTutorialAndASecondRun) {
        Play play(TutorialDocument(R"(<tutorial id="t"><steps><step id="a" confirm="true"/></steps></tutorial><tutorial id="u"><steps><step id="b" confirm="true"/></steps></tutorial>)"));
        const auto unknown = play.runner.Start("missing");
        ASSERT_FALSE(unknown.has_value());
        EXPECT_EQ(unknown.error().status, TutorialStatus::unknown_tutorial);
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);

        ASSERT_NO_FATAL_FAILURE(play.Begin("u"));
        play.runner.Update();
        const uint64_t running = play.runner.GetVersion();
        const auto second = play.runner.Start("t");
        ASSERT_FALSE(second.has_value());
        EXPECT_EQ(second.error().status, TutorialStatus::busy);
        play.ExpectAt("b", TutorialPhase::Active);
        EXPECT_EQ(play.runner.GetTutorial(), play.library.Find("u"));
        EXPECT_EQ(play.runner.GetVersion(), running);
    }

    TEST(TutorialRunnerTest, ASteadyUpdateAllocatesNothing) {
        Play play(OneTutorial(R"(<step id="a"><when expr="view.turn > 0 && view.melds < 4"/><done expr="view.discards * 2 > view.needed + 4"/></step>)"));
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.runner.Update();
        play.ExpectAt("a", TutorialPhase::Waiting);
        ExpectNoAllocations([&play] { play.runner.Update(); });
        play.game.view.turn = 1;
        play.runner.Update();
        play.ExpectAt("a", TutorialPhase::Active);
        ExpectNoAllocations([&play] { play.runner.Update(); });
    }

}  // namespace BECore::Tests
