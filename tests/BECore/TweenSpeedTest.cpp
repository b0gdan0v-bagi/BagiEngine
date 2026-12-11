#include <BECore/Animation/TweenManager.h>
#include <Common/AllocCheck.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        // Times and durations are powers of two, so the sums are exact in floating point
        constexpr float kEighth = 0.125f;
        constexpr float kQuarter = 0.25f;
        constexpr float kHalf = 0.5f;
        constexpr float kThreeQuarters = 0.75f;
        constexpr float kOne = 1.0f;
        constexpr float kTwo = 2.0f;
        constexpr float kTo = 100.0f;
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

        /// A clip of @p duration seconds that writes 0 to 100 into @p value
        Timeline MakeRamp(float& value, float duration = kOne) {
            Timeline timeline;
            timeline.Append<float>(0.0f, kTo, {.duration = duration}, [&value](const float& written) { value = written; });
            return timeline;
        }

        /// The same ramp there and back, without end
        Timeline MakeEndlessYoyo(float& value) {
            Timeline timeline = MakeRamp(value);
            timeline.Yoyo().RepeatForever();
            return timeline;
        }

    }  // namespace

    TEST(TweenSpeedTest, DoubleSpeedCoversTheClipInHalfTheFrames) {
        TweenManager tweens;
        float value = -1.0f;
        const auto handle = tweens.Play(MakeRamp(value));
        EXPECT_TRUE(handle->SetSpeed(kTwo));

        tweens.Advance(kEighth);
        EXPECT_FLOAT_EQ(value, 25.0f);
        tweens.Advance(kEighth);
        EXPECT_FLOAT_EQ(value, 50.0f);
        tweens.Advance(kEighth);
        EXPECT_FLOAT_EQ(value, 75.0f);
        EXPECT_FALSE(handle->IsFinished());
        tweens.Advance(kEighth);
        EXPECT_FLOAT_EQ(value, kTo);
        EXPECT_EQ(handle->GetState(), TweenState::Completed);
        EXPECT_FLOAT_EQ(handle->GetTime(), kOne);
    }

    TEST(TweenSpeedTest, HalfSpeedTakesTwiceTheFrames) {
        TweenManager tweens;
        float value = -1.0f;
        const auto handle = tweens.Play(MakeRamp(value));
        EXPECT_TRUE(tweens.SetSpeed(handle, kHalf));

        tweens.Advance(kQuarter);
        EXPECT_FLOAT_EQ(value, 12.5f);
        tweens.Advance(kQuarter);
        EXPECT_FLOAT_EQ(value, 25.0f);
        for (int frame = 0; frame < 5; ++frame) {
            EXPECT_FALSE(handle->IsFinished());
            tweens.Advance(kQuarter);
        }
        EXPECT_FLOAT_EQ(value, 87.5f);
        tweens.Advance(kQuarter);
        EXPECT_FLOAT_EQ(value, kTo);
        EXPECT_TRUE(handle->IsFinished());
    }

    TEST(TweenSpeedTest, ASpeedOfOneChangesNothing) {
        TweenManager tweens;
        float value = -1.0f;
        const auto handle = tweens.Play(MakeRamp(value));
        EXPECT_TRUE(handle->SetSpeed(1.0f));
        tweens.Advance(kQuarter);
        EXPECT_FLOAT_EQ(value, 25.0f);
        EXPECT_FLOAT_EQ(handle->GetTime(), kQuarter);
    }

    TEST(TweenSpeedTest, ASpeedChangeInTheMiddleGoesOnFromWhereTheTimeStood) {
        TweenManager tweens;
        float value = -1.0f;
        const auto handle = tweens.Play(MakeRamp(value));
        tweens.Advance(kQuarter);
        EXPECT_FLOAT_EQ(value, 25.0f);

        EXPECT_TRUE(handle->SetSpeed(kTwo));
        EXPECT_FLOAT_EQ(handle->GetTime(), kQuarter);
        EXPECT_FLOAT_EQ(value, 25.0f);  // nothing is written by the change itself
        tweens.Advance(kEighth);
        EXPECT_FLOAT_EQ(value, 50.0f);

        EXPECT_TRUE(handle->SetSpeed(kHalf));
        tweens.Advance(kHalf);
        EXPECT_FLOAT_EQ(value, 75.0f);
        EXPECT_FLOAT_EQ(handle->GetTime(), kThreeQuarters);
    }

    TEST(TweenSpeedTest, TheDelayIsGameTimeAndTheSpeedScalesWhatIsLeftAfterIt) {
        TweenManager tweens;
        float value = -1.0f;
        const auto handle = tweens.Play(MakeRamp(value), kHalf);
        handle->SetSpeed(kTwo);

        tweens.Advance(kQuarter);
        EXPECT_FLOAT_EQ(value, -1.0f);  // a delay of half a second is half a second whatever the speed
        EXPECT_EQ(handle->GetState(), TweenState::Waiting);
        EXPECT_FLOAT_EQ(handle->GetTime(), 0.0f);

        tweens.Advance(kHalf);  // a quarter of the delay is left over: half a clip second at double speed
        EXPECT_FLOAT_EQ(value, 50.0f);
        EXPECT_FLOAT_EQ(handle->GetTime(), kHalf);
    }

    TEST(TweenSpeedTest, AnEndlessYoyoRunKeepsItsPaceAndItsClock) {
        TweenManager tweens;
        float value = -1.0f;
        const auto handle = tweens.Play(MakeEndlessYoyo(value));
        handle->SetSpeed(kTwo);

        tweens.Advance(kThreeQuarters / kTwo);
        EXPECT_FLOAT_EQ(value, 75.0f);
        EXPECT_FLOAT_EQ(handle->GetTime(), kThreeQuarters);
        tweens.Advance(kThreeQuarters / kTwo);  // clip time 1.5: half way back
        EXPECT_FLOAT_EQ(value, 50.0f);
        EXPECT_FLOAT_EQ(handle->GetTime(), 1.5f);

        handle->SetSpeed(kHalf);
        tweens.Advance(kOne);  // clip time 2: the forward leg again at its start
        EXPECT_FLOAT_EQ(value, 0.0f);
        EXPECT_FLOAT_EQ(handle->GetTime(), kTwo);
        EXPECT_FALSE(handle->IsFinished());
    }

    TEST(TweenSpeedTest, ADelayedEndlessRunScalesOnlyWhatFollowsTheDelay) {
        TweenManager tweens;
        float value = -1.0f;
        const auto handle = tweens.Play(MakeEndlessYoyo(value), kHalf);
        handle->SetSpeed(kTwo);

        tweens.Advance(kQuarter);
        EXPECT_FLOAT_EQ(handle->GetTime(), 0.0f);
        tweens.Advance(kHalf);
        EXPECT_FLOAT_EQ(handle->GetTime(), kHalf);
        EXPECT_FLOAT_EQ(value, 50.0f);
    }

    TEST(TweenSpeedTest, ASeekTakesClipSecondsWhateverTheSpeed) {
        TweenManager tweens;
        float value = -1.0f;
        const auto handle = tweens.Play(MakeRamp(value));
        handle->SetSpeed(kTwo);

        EXPECT_TRUE(handle->Seek(kHalf));
        EXPECT_FLOAT_EQ(value, 50.0f);
        EXPECT_FLOAT_EQ(handle->GetTime(), kHalf);
        tweens.Advance(kEighth);
        EXPECT_FLOAT_EQ(value, 75.0f);
        EXPECT_TRUE(handle->Seek(0.0f));
        EXPECT_FLOAT_EQ(handle->GetTime(), 0.0f);
    }

    TEST(TweenSpeedTest, GetTimeCountsTheRunWithoutTheDelayAndWithTheRepeats) {
        TweenManager tweens;
        float value = -1.0f;
        Timeline repeated = MakeRamp(value);
        repeated.Repeat(2);
        const auto handle = tweens.Play(std::move(repeated), kHalf);
        EXPECT_FLOAT_EQ(handle->GetTime(), 0.0f);

        tweens.Advance(kQuarter);
        EXPECT_FLOAT_EQ(handle->GetTime(), 0.0f);  // waiting
        tweens.Advance(kHalf);
        EXPECT_FLOAT_EQ(handle->GetTime(), kQuarter);
        tweens.Advance(kOne);
        EXPECT_FLOAT_EQ(handle->GetTime(), 1.25f);  // into the second iteration
        EXPECT_FLOAT_EQ(value, 25.0f);
        tweens.Advance(kOne);
        EXPECT_TRUE(handle->IsFinished());
        EXPECT_FLOAT_EQ(handle->GetTime(), kTwo);
    }

    TEST(TweenSpeedTest, ACancelledRunKeepsWhereItStopped) {
        TweenManager tweens;
        float value = -1.0f;
        const auto finite = tweens.Play(MakeRamp(value));
        const auto endless = tweens.Play(MakeEndlessYoyo(value));
        const auto waiting = tweens.Play(MakeRamp(value), kOne);
        tweens.Advance(kHalf);
        finite->Cancel();
        endless->Cancel();
        waiting->Cancel();
        tweens.Advance(kHalf);

        EXPECT_FLOAT_EQ(finite->GetTime(), kHalf);
        EXPECT_FLOAT_EQ(endless->GetTime(), kHalf);
        EXPECT_FLOAT_EQ(waiting->GetTime(), 0.0f);
    }

    TEST(TweenSpeedTest, GetTimeOfATweenThatIsNotAPlayedTimeline) {
        TweenManager tweens;
        const auto start = tweens.Start<float>(0.0f, kTo, {.duration = kOne, .delay = kQuarter}, [](const float&) {});
        const auto loop = tweens.Loop<float>(0.0f, kTo, {.duration = kOne}, [](const float&) {});
        tweens.Advance(kHalf);
        EXPECT_FLOAT_EQ(start->GetTime(), kQuarter);
        EXPECT_FLOAT_EQ(loop->GetTime(), kHalf);
        tweens.Advance(kThreeQuarters);
        EXPECT_FLOAT_EQ(start->GetTime(), kOne);
        EXPECT_TRUE(start->IsFinished());
        EXPECT_FLOAT_EQ(loop->GetTime(), kQuarter);  // into the second turn
    }

    TEST(TweenSpeedTest, ARefusedSpeedChangesNothing) {
        TweenManager tweens;
        float value = -1.0f;
        const auto handle = tweens.Play(MakeRamp(value));
        ASSERT_TRUE(handle->SetSpeed(kTwo));

        for (const float refused : {0.0f, -1.0f, -0.0f, kNaN, kInfinity, -kInfinity}) {
            EXPECT_FALSE(handle->SetSpeed(refused)) << refused;
            EXPECT_FALSE(tweens.SetSpeed(handle, refused)) << refused;
        }
        tweens.Advance(kEighth);
        EXPECT_FLOAT_EQ(value, 25.0f);  // still double speed
    }

    TEST(TweenSpeedTest, OnlyALivePlayedTimelineTakesASpeed) {
        TweenManager tweens;
        float value = -1.0f;
        const auto start = tweens.Start<float>(0.0f, kTo, {.duration = kOne}, [](const float&) {});
        const auto loop = tweens.Loop<float>(0.0f, kTo, {.duration = kOne}, [](const float&) {});
        const auto delay = tweens.Delay(kOne);
        const auto played = tweens.Play(MakeRamp(value));
        const auto cancelled = tweens.Play(MakeRamp(value));
        cancelled->Cancel();

        EXPECT_FALSE(start->SetSpeed(kTwo));
        EXPECT_FALSE(loop->SetSpeed(kTwo));
        EXPECT_FALSE(delay->SetSpeed(kTwo));
        EXPECT_FALSE(cancelled->SetSpeed(kTwo));
        EXPECT_FALSE(tweens.SetSpeed(IntrusivePtr<TweenHandle>(), kTwo));
        EXPECT_TRUE(played->SetSpeed(kTwo));

        tweens.Advance(kOne);  // the start is at its end, the played one at double speed is past it too
        EXPECT_TRUE(played->IsFinished());
        EXPECT_FALSE(played->SetSpeed(kTwo));
        EXPECT_FALSE(start->SetSpeed(kTwo));
        TweenManager other;
        const auto foreign = other.Play(MakeRamp(value));
        EXPECT_FALSE(tweens.SetSpeed(foreign, kTwo));
    }

    TEST(TweenSpeedTest, ASetterOfTheRunMayChangeTheSpeed) {
        TweenManager tweens;
        IntrusivePtr<TweenHandle> handle;
        float value = -1.0f;
        Timeline timeline;
        timeline.Append<float>(0.0f, kTo, {.duration = kOne}, [&](const float& written) {
            value = written;
            EXPECT_TRUE(handle->SetSpeed(kTwo));
        });
        handle = tweens.Play(std::move(timeline));

        tweens.Advance(kEighth);
        EXPECT_FLOAT_EQ(value, 12.5f);  // the step that called it was a speed of one
        tweens.Advance(kEighth);
        EXPECT_FLOAT_EQ(value, 37.5f);
    }

    TEST(TweenSpeedTest, ACallbackOfTheRunMayChangeTheSpeed) {
        TweenManager tweens;
        IntrusivePtr<TweenHandle> handle;
        float value = -1.0f;
        Timeline timeline = MakeRamp(value);
        timeline.InsertCallback(kQuarter, [&] { EXPECT_TRUE(handle->SetSpeed(kTwo)); });
        handle = tweens.Play(std::move(timeline));

        tweens.Advance(kQuarter);
        EXPECT_FLOAT_EQ(value, 25.0f);
        tweens.Advance(kEighth);
        EXPECT_FLOAT_EQ(value, 50.0f);
    }

    TEST(TweenSpeedTest, ACallbackOfAnotherTweenMayChangeTheSpeed) {
        TweenManager tweens;
        float value = -1.0f;
        const auto handle = tweens.Play(MakeRamp(value));
        tweens.Delay(kQuarter, [&] { EXPECT_TRUE(handle->SetSpeed(kTwo)); });

        tweens.Advance(kQuarter);
        EXPECT_FLOAT_EQ(value, 25.0f);
        tweens.Advance(kEighth);
        EXPECT_FLOAT_EQ(value, 50.0f);
    }

    TEST(TweenSpeedTest, SpeedAndTimeAllocateNothing) {
        TweenManager tweens;
        float value = -1.0f;
        const auto finite = tweens.Play(MakeRamp(value, kTwo));
        const auto endless = tweens.Play(MakeEndlessYoyo(value));
        float sink = 0.0f;
        ExpectNoAllocations([&] {
            finite->SetSpeed(kHalf);
            endless->SetSpeed(kTwo);
            tweens.Advance(kEighth);
            sink += finite->GetTime() + endless->GetTime();
            finite->SetSpeed(kQuarter);
            tweens.Advance(kEighth);
            sink += finite->GetTime() + endless->GetTime();
        });
        EXPECT_GT(sink, 0.0f);
    }

}  // namespace BECore::Tests
