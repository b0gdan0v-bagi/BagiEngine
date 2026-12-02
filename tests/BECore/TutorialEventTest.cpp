// The named events of a tutorial and the situations its steps ask the game for (Tutorial/TutorialRunner.h, TutorialDeliveries.h,
// TutorialHost.h): which delivery a wait hears, when the subscriptions end and what the host may do while it prepares.

#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/TutorialTestSupport.h>
#include <BECore/TutorialTestTypes.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using TutorialTestData::TutorialTestDiscarded;
    using TutorialTestData::TutorialTestDrawn;

    namespace {

        /// A library, its scripted game and a runner over both
        struct Play {
            explicit Play(StringView steps) : library(RequireTutorials(OneTutorial(steps))) {}

            /// The id of the current step, empty when idle
            [[nodiscard]] StringView Step() const {
                const TutorialStep* step = runner.GetStep();
                return step != nullptr ? step->id.ToStringView() : StringView{};
            }

            void ExpectAt(StringView step, TutorialPhase phase) const {
                EXPECT_EQ(Step(), step);
                EXPECT_EQ(runner.GetPhase(), phase);
            }

            void Begin() {
                const auto started = runner.Start("t");
                ASSERT_TRUE(started.has_value()) << started.error().message.c_str();
            }

            void UpdateAt(StringView step, TutorialPhase phase) {
                runner.Update();
                ExpectAt(step, phase);
            }

            [[nodiscard]] Optional<TutorialStatus> Refusal() {
                const auto started = runner.Start("t");
                return started.has_value() ? Optional<TutorialStatus>{} : Optional<TutorialStatus>{started.error().status};
            }

            [[nodiscard]] String RecordedStep() const {
                const TutorialRecord* record = progress.Find("t");
                return record != nullptr ? record->step : String("no record");
            }

            const TutorialLibrary library;
            ScriptedTutorialGame game{library};
            TutorialProgress progress;
            TutorialRunner runner{library, game, progress, game.strings};
        };

        constexpr StringView kDrawThenDiscard = R"(<step id="a" startEvent="TutorialTestDrawn" doneEvent="TutorialTestDiscarded"/><step id="b" confirm="true"/>)";

        constexpr StringView kTwoSituations = R"(<step id="a" confirm="true"><situation name="deal" argument="pung"/></step>
            <step id="b" confirm="true"><situation name="deal" argument="kong"/></step><step id="c" confirm="true"/>)";

    }  // namespace

    TEST(TutorialEventTest, AnEventStartsAndEndsAStep) {
        Play play(kDrawThenDiscard);
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.UpdateAt("a", TutorialPhase::Waiting);
        TutorialTestDiscarded::Emit();
        play.UpdateAt("a", TutorialPhase::Waiting);

        const uint64_t version = play.runner.GetVersion();
        TutorialTestDrawn::Emit();
        EXPECT_EQ(play.runner.GetVersion(), version) << "a delivery decides nothing";
        play.UpdateAt("a", TutorialPhase::Active);
        play.UpdateAt("a", TutorialPhase::Active);
        TutorialTestDiscarded::Emit();
        play.ExpectAt("a", TutorialPhase::Active);
        play.UpdateAt("b", TutorialPhase::Waiting);
    }

    TEST(TutorialEventTest, TheConditionOfAStepFiltersItsEvent) {
        Play play(R"(<step id="a" startEvent="TutorialTestDrawn" doneEvent="TutorialTestDiscarded"><when expr="view.turn > 0"/><done expr="view.melds > 0"/></step>
            <step id="b" confirm="true"/>)");
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        TutorialTestDrawn::Emit();
        play.UpdateAt("a", TutorialPhase::Waiting);
        play.game.view.turn = 1;
        play.UpdateAt("a", TutorialPhase::Waiting);
        TutorialTestDrawn::Emit();
        play.UpdateAt("a", TutorialPhase::Active);

        TutorialTestDiscarded::Emit();
        play.UpdateAt("a", TutorialPhase::Active);
        play.game.view.melds = 1;
        play.UpdateAt("a", TutorialPhase::Active);
        TutorialTestDiscarded::Emit();
        play.UpdateAt("b", TutorialPhase::Waiting);
    }

    TEST(TutorialEventTest, AnEventBeforeTheWaitDoesNotCount) {
        Play play(R"(<step id="a" confirm="true"/>
            <step id="b" startEvent="TutorialTestDrawn" confirm="true"/>
            <step id="c" doneEvent="TutorialTestDiscarded"><when expr="view.turn > 0"/></step>)");
        TutorialTestDrawn::Emit();
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.UpdateAt("a", TutorialPhase::Active);
        TutorialTestDrawn::Emit();
        ASSERT_TRUE(play.runner.Confirm());
        play.UpdateAt("b", TutorialPhase::Waiting);
        TutorialTestDrawn::Emit();
        play.UpdateAt("b", TutorialPhase::Active);

        // A delivery while the step still waits, and one after a confirm but before the step is active
        TutorialTestDiscarded::Emit();
        ASSERT_TRUE(play.runner.Confirm());
        play.UpdateAt("c", TutorialPhase::Waiting);
        TutorialTestDiscarded::Emit();
        play.game.view.turn = 1;
        play.UpdateAt("c", TutorialPhase::Active);
        play.UpdateAt("c", TutorialPhase::Active);
        TutorialTestDiscarded::Emit();
        play.runner.Update();
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
    }

    TEST(TutorialEventTest, TwoDeliveriesInOneFrameFinishTwoSteps) {
        Play play(R"(<step id="a" doneEvent="TutorialTestDiscarded"/><step id="b" doneEvent="TutorialTestDiscarded"/><step id="c" confirm="true"/>)");
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.UpdateAt("a", TutorialPhase::Active);
        TutorialTestDiscarded::Emit();
        TutorialTestDiscarded::Emit();
        play.UpdateAt("b", TutorialPhase::Waiting);
        play.UpdateAt("b", TutorialPhase::Active);
        play.UpdateAt("c", TutorialPhase::Waiting);
    }

    TEST(TutorialEventTest, WhatCameBeforeTheDeliveryThatWasTakenDoesNotCount) {
        Play play(R"(<step id="a" doneEvent="TutorialTestDiscarded"/><step id="b" startEvent="TutorialTestDrawn" confirm="true"/>)");
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.UpdateAt("a", TutorialPhase::Active);
        TutorialTestDrawn::Emit();
        TutorialTestDiscarded::Emit();
        play.UpdateAt("b", TutorialPhase::Waiting);
        play.UpdateAt("b", TutorialPhase::Waiting);
    }

    TEST(TutorialEventTest, OneDeliveryDoesNotBothStartAndEndAStep) {
        constexpr StringView kSame = R"(<step id="a" startEvent="TutorialTestDiscarded" doneEvent="TutorialTestDiscarded"/><step id="b" confirm="true"/>)";
        Play play(kSame);
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        TutorialTestDiscarded::Emit();
        play.UpdateAt("a", TutorialPhase::Active);
        play.UpdateAt("a", TutorialPhase::Active);
        TutorialTestDiscarded::Emit();
        play.UpdateAt("b", TutorialPhase::Waiting);

        Play twice(kSame);
        ASSERT_NO_FATAL_FAILURE(twice.Begin());
        TutorialTestDiscarded::Emit();
        TutorialTestDiscarded::Emit();
        twice.UpdateAt("a", TutorialPhase::Active);
        twice.UpdateAt("b", TutorialPhase::Waiting);
    }

    TEST(TutorialEventTest, AFloodOfOneEventKeepsRoomForAnother) {
        Play play(kDrawThenDiscard);
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        for (int32_t emitted = 0; emitted < 100; ++emitted) {
            TutorialTestDiscarded::Emit();
        }
        TutorialTestDrawn::Emit();
        play.UpdateAt("a", TutorialPhase::Active);
    }

    TEST(TutorialEventTest, TheSubscriptionsEndWithTheRun) {
        Play play(kDrawThenDiscard);
        EXPECT_EQ(play.runner.GetListenedEventCount(), 0u);

        ASSERT_NO_FATAL_FAILURE(play.Begin());
        EXPECT_EQ(play.runner.GetListenedEventCount(), 2u);
        play.runner.Stop();
        EXPECT_EQ(play.runner.GetListenedEventCount(), 0u);

        ASSERT_NO_FATAL_FAILURE(play.Begin());
        ASSERT_TRUE(play.runner.Skip());
        EXPECT_EQ(play.runner.GetListenedEventCount(), 0u);

        ASSERT_TRUE(play.runner.Replay("t").has_value());
        ASSERT_TRUE(play.runner.Advance());
        ASSERT_TRUE(play.runner.Advance());
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
        EXPECT_EQ(play.runner.GetListenedEventCount(), 0u);

        // A runner that dies while it listens leaves nothing to call
        {
            TutorialProgress progress;
            TutorialRunner dying(play.library, play.game, progress, play.game.strings);
            ASSERT_TRUE(dying.Start("t").has_value());
        }
        TutorialTestDrawn::Emit();
        TutorialTestDiscarded::Emit();
    }

    TEST(TutorialEventTest, ADeliveryAndAnUpdateThatDropsItAllocateNothing) {
        Play play(kDrawThenDiscard);
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        ExpectNoAllocations([&play] {
            // Deliveries the waiting step has no use for, dropped by the update that follows
            for (int32_t emitted = 0; emitted < 40; ++emitted) {
                TutorialTestDiscarded::Emit();
                play.runner.Update();
            }
            for (int32_t emitted = 0; emitted < 40; ++emitted) {
                TutorialTestDrawn::Emit();
                TutorialTestDiscarded::Emit();
            }
        });
        play.UpdateAt("a", TutorialPhase::Active);
    }

    TEST(TutorialEventTest, ASituationIsAskedForOnceWhenItsStepBeginsToWait) {
        Play play(kTwoSituations);
        play.game.situations = {"deal"_intern};
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        EXPECT_EQ(play.game.requests, (Vector<String>{"deal:pung"}));
        play.UpdateAt("a", TutorialPhase::Active);
        play.UpdateAt("a", TutorialPhase::Active);
        EXPECT_EQ(play.game.requests.size(), 1u);
        ASSERT_TRUE(play.runner.Confirm());
        EXPECT_EQ(play.game.requests, (Vector<String>{"deal:pung", "deal:kong"}));

        play.runner.Stop();
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        EXPECT_EQ(play.game.requests, (Vector<String>{"deal:pung", "deal:kong", "deal:kong"})) << "asked again by a resume";
    }

    TEST(TutorialEventTest, APassedOverStepAsksForNothing) {
        Play play(R"(<step id="a" confirm="true"><situation name="deal" argument="pung"/></step>
            <step id="b" confirm="true" next="a"/>)");
        play.game.situations = {"deal"_intern};
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.runner.Update();
        ASSERT_TRUE(play.runner.Confirm());
        play.runner.Update();
        play.runner.Stop();
        play.game.requests.clear();

        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.runner.Update();
        ASSERT_TRUE(play.runner.Confirm());
        play.ExpectAt("b", TutorialPhase::Waiting);
        EXPECT_TRUE(play.game.requests.empty());
    }

    TEST(TutorialEventTest, ATutorialWithASituationTheGameLacksDoesNotStart) {
        Play play(R"(<step id="a" confirm="true"/><step id="b" confirm="true"><situation name="deal"/></step>)");
        const auto started = play.runner.Start("t");
        ASSERT_FALSE(started.has_value());
        EXPECT_EQ(started.error().status, TutorialStatus::missing_situation);
        EXPECT_NE(started.error().message.find("step 'b'"), String::npos) << started.error().message.c_str();
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
        EXPECT_EQ(play.progress.Find("t"), nullptr);

        play.game.situations = {"deal"_intern};
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        ASSERT_TRUE(play.runner.Skip());
        play.game.situations.clear();
        const auto replayed = play.runner.Replay("t");
        ASSERT_FALSE(replayed.has_value());
        EXPECT_EQ(replayed.error().status, TutorialStatus::missing_situation);
        EXPECT_NE(play.progress.Find("t"), nullptr) << "a replay that begins nothing forgets nothing";
    }

    TEST(TutorialEventTest, ASituationTheGameCannotPrepareEndsTheRunUnfinished) {
        Play play(kTwoSituations);
        play.game.situations = {"deal"_intern};
        play.game.prepare = [] { return false; };
        EXPECT_EQ(play.Refusal(), TutorialStatus::situation_failed);
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
        EXPECT_EQ(play.runner.GetListenedEventCount(), 0u);
        EXPECT_EQ(play.RecordedStep(), "a");

        play.game.prepare = {};
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.runner.Update();
        play.game.prepare = [] { return false; };
        EXPECT_TRUE(play.runner.Confirm()) << "the step it confirmed did end";
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
        EXPECT_EQ(play.RecordedStep(), "b");
        EXPECT_EQ(play.progress.Find("t")->state, TutorialRecordState::InProgress);
    }

    TEST(TutorialEventTest, AnEventTheHostEmitsWhileItPreparesCounts) {
        Play play(R"(<step id="a" startEvent="TutorialTestDrawn" doneEvent="TutorialTestDiscarded"><situation name="deal"/></step><step id="b" confirm="true"/>)");
        play.game.situations = {"deal"_intern};
        play.game.prepare = [] {
            TutorialTestDrawn::Emit();
            TutorialTestDiscarded::Emit();
            return true;
        };
        ASSERT_NO_FATAL_FAILURE(play.Begin());
        play.UpdateAt("a", TutorialPhase::Active);
        play.UpdateAt("b", TutorialPhase::Waiting);
    }

    TEST(TutorialEventTest, TheHostMayLeaveTheTutorialWhileItPrepares) {
        Play play(kTwoSituations);
        play.game.situations = {"deal"_intern};
        play.game.prepare = [&play] {
            EXPECT_TRUE(play.runner.Skip());
            return false;
        };
        ASSERT_TRUE(play.runner.Start("t").has_value()) << "the answer of a host that left is about nothing";
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
        EXPECT_EQ(play.progress.Find("t")->state, TutorialRecordState::Skipped);

        play.game.prepare = {};
        ASSERT_TRUE(play.runner.Replay("t").has_value());
        play.runner.Update();
        play.game.prepare = [&play] {
            play.runner.Stop();
            return true;
        };
        EXPECT_TRUE(play.runner.Confirm());
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);
        EXPECT_EQ(play.RecordedStep(), "b");
    }

}  // namespace BECore::Tests
