// The control methods of the tutorials (Tutorial/TutorialControl.h) on a service and a hub of their own: the answers, every refusal
// and what is left when a runner or a hub goes.

#include <BECore/GameManager/CoreManager.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Tutorial/TutorialControl.h>
#include <BECore/Tutorial/TutorialHub.h>
#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/TutorialTestSupport.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kUnknownId = "tutorial_nobody_knows_8d1f";
        constexpr size_t kHostileLength = 10000;

        constexpr StringView kTwoTutorials = R"(
            <tutorial id="first"><steps>
                <step id="a" confirm="true" text="tutorial.a"/>
                <step id="b" doneEvent="TutorialTestDrawn" input="Target"><target rect="spot"/><when expr="view.turn > 0"/></step>
            </steps></tutorial>
            <tutorial id="second"><steps><step id="deal" confirm="true"><situation name="deal" argument="x"/></step></steps></tutorial>)";

        /// A library, its scripted game and a runner over both
        struct Play {
            Play() {
                EXPECT_TRUE(game.strings.Set("en"_intern, "tutorial.a", "Press on"));
            }

            const TutorialLibrary library = RequireTutorials(TutorialDocument(kTwoTutorials));
            ScriptedTutorialGame game{library};
            TutorialProgress progress;
            TutorialRunner runner{library, game, progress, game.strings};
        };

        class TutorialControlTest : public ::testing::Test {
        protected:
            void SetUp() override {
                RegisterTutorialControl(service, hub);
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallControlText(service, ++nextId, method, params);
            }

            /// The `state` of the tutorial @p id in the `tutorials` of @p result
            static String StateOf(JsonView result, StringView id) {
                for (const JsonView entry : MemberOf(result, "tutorials").Items()) {
                    if (StringOf(entry, "id") == id) {
                        return StringOf(entry, "state");
                    }
                }
                return {};
            }

            TutorialHub hub;
            ControlService service;
            int64_t nextId = 0;
        };

    }  // namespace

    TEST_F(TutorialControlTest, WithNoRunnerTheStateSaysSoAndNothingMoves) {
        const ControlReply state = Call("tutorial_state");
        ASSERT_TRUE(state.IsOk()) << String(state.Text()).c_str();
        EXPECT_EQ(RawOf(state.View(), "result"), R"({"attached":false,"phase":"idle","tutorials":[]})");

        EXPECT_EQ(Call("tutorial_start", R"({"id":"first"})").ErrorCode(), "no_tutorial");
        EXPECT_EQ(Call("tutorial_advance").ErrorCode(), "no_tutorial");
        EXPECT_EQ(Call("tutorial_skip").ErrorCode(), "no_tutorial");
    }

    TEST_F(TutorialControlTest, ATutorialIsStartedAndAdvancedToItsEnd) {
        Play play;
        play.game.situations.push_back("deal"_intern);
        play.runner.AttachTo(hub);

        const ControlReply started = Call("tutorial_start", R"({"id":"first"})");
        ASSERT_TRUE(started.IsOk()) << String(started.Text()).c_str();
        EXPECT_EQ(
            RawOf(started.View(), "result"),
            R"({"attached":true,"confirm":true,"phase":"waiting","step":"a","stepCount":2,"stepIndex":0,"tutorial":"first","tutorials":[{"id":"first","state":"inProgress"},{"id":"second","state":"new"}]})");

        play.runner.Update();
        const ControlReply active = Call("tutorial_state");
        EXPECT_EQ(StringOf(active.Result(), "phase"), "active");
        EXPECT_EQ(StringOf(active.Result(), "text"), "Press on");

        const ControlReply second = Call("tutorial_advance");
        EXPECT_EQ(StringOf(second.Result(), "step"), "b");
        EXPECT_EQ(IntOf(second.Result(), "stepIndex"), 1);
        EXPECT_EQ(BoolOf(second.Result(), "confirm"), false);
        EXPECT_EQ(RawOf(second.Result(), "text"), "");

        const ControlReply finished = Call("tutorial_advance");
        ASSERT_TRUE(finished.IsOk()) << String(finished.Text()).c_str();
        EXPECT_EQ(StringOf(finished.Result(), "phase"), "idle");
        EXPECT_EQ(RawOf(finished.Result(), "tutorial"), "");
        EXPECT_EQ(StateOf(finished.Result(), "first"), "completed");
    }

    TEST_F(TutorialControlTest, WhatAStepAsksOfTheScreenIsToldWhileItIsActive) {
        Play play;
        play.game.spot = Rect{1.0f, 2.0f, 3.0f, 4.0f};
        play.runner.AttachTo(hub);
        const ControlReply waiting = Call("tutorial_start", R"({"id":"first"})");
        EXPECT_EQ(RawOf(waiting.Result(), "input"), "");

        play.runner.Update();
        const ControlReply plain = Call("tutorial_state");
        EXPECT_EQ(StringOf(plain.Result(), "input"), "all");
        EXPECT_EQ(RawOf(plain.Result(), "target"), "");

        const ControlReply next = Call("tutorial_advance");
        EXPECT_EQ(StringOf(next.Result(), "phase"), "waiting");
        EXPECT_EQ(RawOf(next.Result(), "input"), "");

        play.game.view.turn = 1;
        play.runner.Update();
        const ControlReply pointed = Call("tutorial_state");
        EXPECT_EQ(StringOf(pointed.Result(), "input"), "target") << String(pointed.Text()).c_str();
        EXPECT_EQ(RawOf(pointed.Result(), "target"), "") << "with no scene there is no screen to place the target on";
    }

    TEST_F(TutorialControlTest, EveryRefusalHasItsCode) {
        Play play;
        play.runner.AttachTo(hub);
        EXPECT_EQ(Call("tutorial_advance").ErrorCode(), "not_running");
        EXPECT_EQ(Call("tutorial_skip").ErrorCode(), "not_running");

        EXPECT_EQ(Call("tutorial_start").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Call("tutorial_start", R"({"id":3})").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Call("tutorial_start", R"({"id":"first","replay":"yes"})").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(play.runner.GetPhase(), TutorialPhase::Idle);

        EXPECT_EQ(Call("tutorial_start", R"({"id":"second"})").ErrorCode(), "missing_situation");
        play.game.situations.push_back("deal"_intern);
        play.game.prepare = [] { return false; };
        EXPECT_EQ(Call("tutorial_start", R"({"id":"second"})").ErrorCode(), "situation_failed");

        ASSERT_TRUE(Call("tutorial_start", R"({"id":"first"})").IsOk());
        EXPECT_EQ(Call("tutorial_start", R"({"id":"first"})").ErrorCode(), "tutorial_busy");
        EXPECT_EQ(Call("tutorial_start", R"({"id":"first","replay":true})").ErrorCode(), "tutorial_busy");

        const ControlReply skipped = Call("tutorial_skip");
        EXPECT_EQ(StateOf(skipped.Result(), "first"), "skipped");
        EXPECT_EQ(Call("tutorial_start", R"({"id":"first","replay":false})").ErrorCode(), "tutorial_finished");
        const ControlReply replayed = Call("tutorial_start", R"({"id":"first","replay":true})");
        EXPECT_EQ(StateOf(replayed.Result(), "first"), "inProgress");
    }

    TEST_F(TutorialControlTest, AnIdOfAClientIsNeverInterned) {
        Play play;
        play.runner.AttachTo(hub);
        const String longId(kHostileLength, 'q');
        for (const StringView id : {kUnknownId, StringView(longId)}) {
            const String params = Format(R"({{"id":"{}","replay":true}})", id);
            const ControlReply reply = Call("tutorial_start", params);
            EXPECT_EQ(reply.ErrorCode(), "unknown_tutorial");
            EXPECT_LT(reply.ErrorMessage().size(), kHostileLength);
            EXPECT_FALSE(PoolString::Find(id).has_value());
        }
    }

    TEST_F(TutorialControlTest, ARunnerThatGoesLeavesNothingBehind) {
        Play first;
        first.runner.AttachTo(hub);
        {
            Play later;
            later.runner.AttachTo(hub);
            EXPECT_EQ(hub.GetRunner(), &later.runner);
            // The replaced one has left already, so its detach takes nothing from the one that replaced it
            first.runner.Detach();
            EXPECT_EQ(hub.GetRunner(), &later.runner);
            ASSERT_TRUE(Call("tutorial_start", R"({"id":"first"})").IsOk());
        }
        const ControlReply state = Call("tutorial_state");
        EXPECT_EQ(BoolOf(state.Result(), "attached"), false);

        first.runner.AttachTo(hub);
        first.runner.AttachTo(hub);
        EXPECT_EQ(hub.GetRunner(), &first.runner);
        first.runner.Detach();
        EXPECT_EQ(hub.GetRunner(), nullptr);
    }

    TEST_F(TutorialControlTest, AHubThatGoesFirstIsForgotten) {
        Play play;
        TutorialHub other;
        {
            TutorialHub shortLived;
            play.runner.AttachTo(shortLived);
        }
        play.runner.AttachTo(other);
        EXPECT_EQ(other.GetRunner(), &play.runner);
    }

    TEST_F(TutorialControlTest, TheEngineOffersItsHubToItsOwnControlService) {
        EngineEnvironment::EnsureCoreServices();
        Play play;
        play.runner.AttachTo(CoreManager::GetTutorials());
        const ControlReply state = CallControlText(CoreManager::GetControlService(), 1, "tutorial_state");
        EXPECT_EQ(BoolOf(state.Result(), "attached"), true) << String(state.Text()).c_str();
    }

}  // namespace BECore::Tests
