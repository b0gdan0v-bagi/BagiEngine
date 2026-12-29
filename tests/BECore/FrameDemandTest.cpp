#include <BECore/Threading/Thread.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/FrameWake.h>
#include <Common/Wait.h>
#include <atomic>
#include <chrono>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        using Clock = FrameDemand::Clock;
        using namespace std::chrono_literals;

        constexpr Clock::duration kFrameDuration = 5ms;

        /// The main loop over a fake clock: a due frame takes kFrameDuration, a wait is sat out to its end
        struct FakeLoop {
            FrameDemand demand;
            FrameSources sources;
            Clock::time_point now = Clock::time_point{} + 1h;
            int frames = 0;

            explicit FakeLoop(FramePacingMode mode = FramePacingMode::OnDemand) {
                FramePacingParams params;
                params.mode = mode;
                demand.Configure(params);
            }

            [[nodiscard]] FramePlan Plan() {
                return demand.Plan(now, sources);
            }

            template <typename TInFrame>
            FramePlan Iterate(TInFrame&& inFrame) {
                const FramePlan plan = Plan();
                if (plan.kind == FramePlanKind::Frame) {
                    demand.BeginFrame(now);
                    inFrame();
                    demand.EndFrame();
                    now += kFrameDuration;
                    ++frames;
                } else {
                    EXPECT_GT(plan.wait, Clock::duration::zero());
                    EXPECT_LE(plan.wait, FrameDemand::kMaxSleep);
                    now += std::max(plan.wait, Clock::duration(1ns));
                }
                return plan;
            }

            FramePlan Iterate() {
                return Iterate([] {});
            }

            /// Runs for @p span of fake time; returns the frames of it
            template <typename TInFrame>
            int RunFor(Clock::duration span, TInFrame&& inFrame) {
                const int before = frames;
                const Clock::time_point end = now + span;
                while (now < end) {
                    Iterate(inFrame);
                }
                return frames - before;
            }

            int RunFor(Clock::duration span) {
                return RunFor(span, [] {});
            }

            /// Runs the frames that are due until the first wait; returns their number
            int RunUntilWait() {
                constexpr int kEnough = 100;
                int count = 0;
                while (count < kEnough && Plan().kind == FramePlanKind::Frame) {
                    Iterate();
                    ++count;
                }
                return count;
            }
        };

        class FrameDemandTest : public ::testing::Test {
        protected:
            void SetUp() override {
                FrameWake::Consume();
            }

            void TearDown() override {
                FrameWake::Consume();
            }
        };

        class FrameWakeTest : public FrameDemandTest {};

    }  // namespace

    TEST_F(FrameDemandTest, AlwaysRunsEveryIterationAndHoldsNothing) {
        FakeLoop loop(FramePacingMode::Always);
        const FrameToken decoration = loop.demand.Hold(AnimationFrameClass::DecorativeLoop);
        FramePacingParams params = loop.demand.GetParams();
        params.lowPower = true;
        loop.demand.Configure(params);

        for (int iteration = 0; iteration < 10; ++iteration) {
            EXPECT_EQ(loop.Iterate().kind, FramePlanKind::Frame);
        }
        EXPECT_FALSE(loop.demand.IsDecorativeHeld());
    }

    TEST_F(FrameDemandTest, AQuietLoopRunsItsSettleFramesThenSleeps) {
        FakeLoop loop;

        EXPECT_EQ(loop.RunFor(10s), FrameDemand::kSettleFrames);
        const FramePlan plan = loop.Plan();
        EXPECT_EQ(plan.kind, FramePlanKind::Sleep);
        EXPECT_EQ(plan.wait, FrameDemand::kMaxSleep);
        EXPECT_EQ(plan.awaitedGameSeconds, 0.0);
    }

    TEST_F(FrameDemandTest, EveryReasonRunsAFrameAndItsSettleFrames) {
        struct Reason {
            const char* name;
            void (*apply)(FakeLoop&);
        };
        const Reason reasons[] = {
            {"wake", [](FakeLoop&) { WakeMainLoop(); }},
            {"request", [](FakeLoop& loop) { loop.demand.Request(); }},
            {"events", [](FakeLoop& loop) { loop.sources.eventsPending = true; }},
            {"work", [](FakeLoop& loop) { loop.sources.workPending = true; }},
            {"full rate service", [](FakeLoop& loop) { loop.sources.fullRate = true; }},
            {"interactive need", [](FakeLoop& loop) { loop.demand.Need(AnimationFrameClass::Interactive); }},
            {"finite need", [](FakeLoop& loop) { loop.demand.Need(AnimationFrameClass::FiniteEffect); }},
            {"wall deadline", [](FakeLoop& loop) { loop.demand.WakeAt(loop.now); }},
            {"service wall deadline", [](FakeLoop& loop) { loop.sources.wallDeadline = loop.now; }},
            {"game deadline", [](FakeLoop& loop) { loop.demand.WakeAtGameTime(0.0); }},
            {"service game deadline", [](FakeLoop& loop) { loop.sources.gameSecondsLeft = 0.0; }},
        };

        for (const Reason& reason : reasons) {
            SCOPED_TRACE(reason.name);
            FakeLoop loop;
            loop.RunUntilWait();

            reason.apply(loop);
            EXPECT_EQ(loop.Iterate().kind, FramePlanKind::Frame);
            loop.sources = {};

            EXPECT_EQ(loop.RunUntilWait(), FrameDemand::kSettleFrames);
        }
    }

    TEST_F(FrameDemandTest, InteractiveAndFiniteTokensKeepTheFullRateUntilGivenBack) {
        for (const AnimationFrameClass frameClass : {AnimationFrameClass::Interactive, AnimationFrameClass::FiniteEffect}) {
            FakeLoop loop;
            loop.RunUntilWait();
            FrameToken first = loop.demand.Hold(frameClass);
            FrameToken second = loop.demand.Hold(frameClass);

            EXPECT_EQ(loop.RunFor(1s), 1s / kFrameDuration);

            FrameToken moved = std::move(first);
            EXPECT_FALSE(first.IsHeld());
            first.Release();            // holds nothing: the demand of `moved` stays
            second = std::move(moved);  // gives the second demand back, so one is left
            EXPECT_EQ(loop.RunFor(1s), 1s / kFrameDuration);

            second.Release();
            EXPECT_EQ(loop.RunUntilWait(), FrameDemand::kSettleFrames);
        }
    }

    TEST_F(FrameDemandTest, ANeedLastsOnlyWhileItIsSaidAgain) {
        FakeLoop loop;
        loop.RunUntilWait();
        loop.demand.Need(AnimationFrameClass::FiniteEffect);

        EXPECT_EQ(loop.RunFor(1s, [&] { loop.demand.Need(AnimationFrameClass::FiniteEffect); }), 1s / kFrameDuration);

        loop.Iterate();
        EXPECT_EQ(loop.RunUntilWait(), FrameDemand::kSettleFrames);
    }

    TEST_F(FrameDemandTest, ADecorativeLoopAloneIsPacedAtItsInterval) {
        FakeLoop loop;
        loop.RunUntilWait();
        const FrameToken decoration = loop.demand.Hold(AnimationFrameClass::DecorativeLoop);
        loop.Iterate();
        const Clock::duration interval = std::chrono::ceil<Clock::duration>(std::chrono::duration<double>(loop.demand.GetParams().decorativeInterval));

        Optional<Clock::time_point> previous;
        int frames = 0;
        const Clock::time_point end = loop.now + 1s;
        while (loop.now < end) {
            const FramePlan plan = loop.Iterate([&] {
                if (previous) {
                    EXPECT_GE(loop.now - *previous, interval);
                }
                previous = loop.now;
                ++frames;
            });
            EXPECT_NE(plan.kind, FramePlanKind::Sleep);
        }
        EXPECT_GE(frames, 1s / interval - 1);
        EXPECT_LE(frames, 1s / interval + 1);
    }

    TEST_F(FrameDemandTest, AnIdleLoopHoldsDecorationUntilInput) {
        FakeLoop loop;
        const FrameToken decoration = loop.demand.Hold(AnimationFrameClass::DecorativeLoop);
        const auto idle = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(loop.demand.GetParams().idleSeconds));

        EXPECT_GT(loop.RunFor(idle - 1s), 0);
        EXPECT_FALSE(loop.demand.IsDecorativeHeld());
        loop.RunFor(2s);
        EXPECT_EQ(loop.RunFor(10s), 0);
        EXPECT_TRUE(loop.demand.IsDecorativeHeld());
        EXPECT_EQ(loop.Plan().kind, FramePlanKind::Sleep);

        loop.demand.Request();  // a frame for another reason finds the decoration held
        loop.Iterate([&] {
            EXPECT_TRUE(loop.demand.IsDecorativeHeld());
            loop.demand.NoteInput(loop.now);
            EXPECT_FALSE(loop.demand.IsDecorativeHeld());
        });
        EXPECT_GT(loop.RunFor(1s), FrameDemand::kSettleFrames);
    }

    TEST_F(FrameDemandTest, LowPowerHoldsDecorationAtOnceAndAnIdleLimitOfZeroNeverDoes) {
        FakeLoop loop;
        FramePacingParams params = loop.demand.GetParams();
        params.idleSeconds = 0.0;
        loop.demand.Configure(params);
        const FrameToken decoration = loop.demand.Hold(AnimationFrameClass::DecorativeLoop);
        loop.RunFor(1h);
        EXPECT_GT(loop.RunFor(1s), FrameDemand::kSettleFrames);

        params.lowPower = true;
        loop.demand.Configure(params);
        EXPECT_TRUE(loop.demand.IsDecorativeHeld());
        loop.RunUntilWait();
        loop.demand.NoteInput(loop.now);
        EXPECT_EQ(loop.RunFor(10s), 0);

        params.lowPower = false;
        loop.demand.Configure(params);
        EXPECT_GT(loop.RunFor(1s), FrameDemand::kSettleFrames);
    }

    TEST_F(FrameDemandTest, TheDeprecatedSetLowPowerAsksForAFrameOnlyWhenItChanges) {
        FakeLoop loop;
        loop.RunUntilWait();

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        loop.demand.SetLowPower(true);
        EXPECT_TRUE(loop.demand.GetParams().lowPower);
        EXPECT_GT(loop.RunUntilWait(), 0);

        loop.demand.SetLowPower(true);
        EXPECT_EQ(loop.RunUntilWait(), 0);
#pragma GCC diagnostic pop
    }

    TEST_F(FrameDemandTest, AWallDeadlineBoundsTheWaitAcrossTheWaitsBeforeIt) {
        FakeLoop loop;
        const Clock::time_point due = loop.now + 2500ms;
        loop.demand.Request();
        while (loop.Plan().kind == FramePlanKind::Frame) {
            loop.Iterate([&] { loop.demand.WakeAt(due); });
        }

        int waits = 0;
        FramePlan plan = loop.Plan();
        while (plan.kind != FramePlanKind::Frame) {
            EXPECT_EQ(plan.wait, std::min(due - loop.now, FrameDemand::kMaxSleep));
            loop.now += plan.wait;
            ++waits;
            plan = loop.Plan();
        }
        EXPECT_EQ(loop.now, due);
        EXPECT_GT(waits, 1);
    }

    TEST_F(FrameDemandTest, ADeadlineThatTheNextFrameDoesNotSayAgainIsForgotten) {
        FakeLoop loop;
        loop.demand.Request();
        loop.Iterate([&] {
            loop.demand.WakeAt(loop.now + 300ms);
            loop.demand.WakeAtGameTime(0.3);
        });
        loop.demand.Request();
        loop.Iterate();
        loop.RunUntilWait();

        const FramePlan plan = loop.Plan();
        EXPECT_EQ(plan.wait, FrameDemand::kMaxSleep);
        EXPECT_EQ(plan.awaitedGameSeconds, 0.0);
    }

    TEST_F(FrameDemandTest, AGameDeadlineIsWaitedAtTheTimeScaleAndNotWhilePaused) {
        FakeLoop loop;
        loop.sources.gameTime = 10.0;
        loop.sources.timeScale = 2.0;
        loop.demand.Request();
        while (loop.Plan().kind == FramePlanKind::Frame) {
            loop.Iterate([&] { loop.demand.WakeAtGameTime(10.5); });
        }

        FramePlan plan = loop.Plan();
        EXPECT_EQ(plan.wait, Clock::duration(250ms));
        EXPECT_EQ(plan.awaitedGameSeconds, 0.5);

        loop.sources.gameSecondsLeft = 0.25;  // a service waits for less
        plan = loop.Plan();
        EXPECT_EQ(plan.wait, Clock::duration(125ms));
        EXPECT_EQ(plan.awaitedGameSeconds, 0.25);

        loop.sources.gamePaused = true;
        plan = loop.Plan();
        EXPECT_EQ(plan.wait, FrameDemand::kMaxSleep);
        EXPECT_EQ(plan.awaitedGameSeconds, 0.0);

        loop.sources.gamePaused = false;
        loop.sources.gameSecondsLeft.reset();
        loop.sources.gameTime = 10.5;
        EXPECT_EQ(loop.Plan().kind, FramePlanKind::Frame);
    }

    TEST_F(FrameDemandTest, AFarGameDeadlineLeavesTheLongestWait) {
        FakeLoop loop;
        loop.RunUntilWait();
        loop.sources.gameSecondsLeft = 1e30;

        const FramePlan plan = loop.Plan();
        EXPECT_EQ(plan.wait, FrameDemand::kMaxSleep);
        EXPECT_EQ(plan.awaitedGameSeconds, 1e30);
    }

    TEST_F(FrameDemandTest, AWakeDuringAFrameGivesAnotherOne) {
        FakeLoop loop;
        loop.demand.Request();
        loop.Iterate();
        for (int frame = 1; frame < FrameDemand::kSettleFrames; ++frame) {
            loop.Iterate();
        }

        // The last settle frame: without the wake the loop would sleep after it
        EXPECT_EQ(loop.Iterate([] { WakeMainLoop(); }).kind, FramePlanKind::Frame);
        EXPECT_EQ(loop.Plan().kind, FramePlanKind::Frame);
    }

    TEST_F(FrameWakeTest, AWakeFromAnotherThreadEndsAWait) {
        ConditionFrameWaiter waiter;
        FrameWake::SetWaiter(&waiter);

        Thread waker("FrameWakeTest", [] {
            std::this_thread::sleep_for(20ms);  // so that the wait is usually on already; the other order must pass too
            WakeMainLoop();
        });
        const Clock::time_point start = Clock::now();
        FrameWake::Wait(kWaitLimit);
        const Clock::duration waited = Clock::now() - start;
        waker.join();
        FrameWake::SetWaiter(nullptr);

        EXPECT_LT(waited, kWaitLimit);
        EXPECT_TRUE(FrameWake::IsRequested());
    }

    TEST_F(FrameWakeTest, AWakeBeforeTheWaitIsNotLost) {
        ConditionFrameWaiter waiter;
        FrameWake::SetWaiter(&waiter);
        WakeMainLoop();

        const Clock::time_point start = Clock::now();
        FrameWake::Wait(kWaitLimit);
        FrameWake::SetWaiter(nullptr);

        EXPECT_LT(Clock::now() - start, kWaitLimit);
    }

    TEST_F(FrameWakeTest, AWaiterTakenAwayMayBeDestroyedWhileAnotherThreadWakes) {
        std::atomic<bool> stop{false};
        Thread waker("FrameWakeTest", [&stop] {
            while (!stop.load()) {
                WakeMainLoop();
            }
        });

        for (int round = 0; round < 200; ++round) {
            auto waiter = MakeUnique<ConditionFrameWaiter>();
            FrameWake::SetWaiter(waiter.get());
            FrameWake::Consume();
            FrameWake::Wait(1ms);
            FrameWake::SetWaiter(nullptr);
        }
        stop.store(true);
        waker.join();
    }

}  // namespace BECore::Tests
