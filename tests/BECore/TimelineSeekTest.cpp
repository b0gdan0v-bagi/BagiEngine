#include <BECore/Animation/TweenManager.h>
#include <Common/AllocCheck.h>
#include <Common/Require.h>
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
        constexpr float kTo = 100.0f;
        constexpr float kGridStep = 0.0625f;
        constexpr float kOffGrid = 0.1f;
        constexpr float kFarPastTheEnd = 1000.0f;
        constexpr int kRepeatCount = 3;
        constexpr int kCallbackBase = 100;  // ids of callback entries in a log

        /// What a timeline wrote: `(property id, value)` in the order of the calls; a callback is `(kCallbackBase + n, 0)`
        using Log = Vector<Pair<int, float>>;
        using Factory = Timeline (*)(Log&);

        TweenSettings Settings(float duration, float delay = 0.0f, EaseType ease = EaseType::Linear) {
            return {.duration = duration, .delay = delay, .ease = ease};
        }

        Timeline& AddTween(Timeline& timeline, Log& log, int id, float duration, float delay = 0.0f, EaseType ease = EaseType::Linear) {
            return timeline.Append<float>(0.0f, kTo, Settings(duration, delay, ease), [&log, id](const float& value) { log.push_back({id, value}); });
        }

        Timeline& JoinTween(Timeline& timeline, Log& log, int id, float duration, float delay = 0.0f, EaseType ease = EaseType::Linear) {
            return timeline.Join<float>(0.0f, kTo, Settings(duration, delay, ease), [&log, id](const float& value) { log.push_back({id, value}); });
        }

        /// An overlap (a joined clip with a delay), a gap, and two clips on one property (2): the later one wins
        Timeline MakeMixed(Log& log) {
            Timeline timeline;
            AddTween(timeline, log, 0, kHalf);
            JoinTween(timeline, log, 1, kQuarter, kEighth, EaseType::QuadOut);
            timeline.AppendDelay(kEighth);
            AddTween(timeline, log, 2, kQuarter, 0.0f, EaseType::BackOut);
            timeline.Insert<float>(kQuarter, 0.0f, kTo, Settings(kHalf), [&log](const float& value) { log.push_back({2, value}); });
            return timeline;
        }

        Timeline MakeRepeated(Log& log) {
            Timeline timeline = MakeMixed(log);
            timeline.Repeat(kRepeatCount);
            return timeline;
        }

        Timeline MakeYoyo(Log& log) {
            Timeline timeline = MakeMixed(log);
            timeline.Repeat(kRepeatCount).Yoyo();
            return timeline;
        }

        /// A sub-timeline with its own repeat and yoyo between two clips, the whole repeated
        Timeline MakeNested(Log& log) {
            Timeline sub;
            AddTween(sub, log, 5, kQuarter, 0.0f, EaseType::CubicIn);
            AddTween(sub, log, 6, kQuarter, kEighth);
            sub.Repeat(2).Yoyo();
            Timeline timeline;
            AddTween(timeline, log, 0, kQuarter);
            timeline.Append(std::move(sub));
            AddTween(timeline, log, 7, kQuarter);
            timeline.Repeat(2);
            return timeline;
        }

        Timeline MakeNestedYoyo(Log& log) {
            Timeline timeline = MakeNested(log);
            timeline.Yoyo();
            return timeline;
        }

        /// Callbacks at the start, in the middle, inside a sub-timeline and at the end; the whole run is repeated and yoyo
        Timeline MakeWithCallbacks(Log& log) {
            Timeline sub;
            AddTween(sub, log, 5, kQuarter);
            sub.AppendCallback([&log] { log.push_back({kCallbackBase + 2, 0.0f}); });
            Timeline timeline;
            timeline.InsertCallback(0.0f, [&log] { log.push_back({kCallbackBase, 0.0f}); });
            AddTween(timeline, log, 0, kQuarter);
            timeline.AppendCallback([&log] { log.push_back({kCallbackBase + 1, 0.0f}); });
            timeline.Append(std::move(sub));
            AddTween(timeline, log, 7, kQuarter);
            timeline.AppendCallback([&log] { log.push_back({kCallbackBase + 3, 0.0f}); });
            timeline.Repeat(2).Yoyo();
            return timeline;
        }

        constexpr Factory kFactories[] = {MakeMixed, MakeRepeated, MakeYoyo, MakeNested, MakeNestedYoyo};

        /// The times of a grid over a run of @p duration, with the ends and a time past it
        Vector<float> TimeGrid(float duration) {
            Vector<float> times{-kEighth, 0.0f, kOffGrid};
            for (float time = kGridStep; time < duration + kHalf; time += kGridStep) {
                times.push_back(time);
            }
            times.push_back(kFarPastTheEnd);
            return times;
        }

        Log FreshEvaluate(Factory factory, float time, bool& finished) {
            Log log;
            Timeline timeline = factory(log);
            timeline.Evaluate(time);
            finished = timeline.IsFinished();
            return log;
        }

        float DurationOf(Factory factory) {
            Log log;
            return factory(log).GetDuration();
        }

        Timeline MakeCancelling(Log& log, TweenHandle*& handle) {
            Timeline timeline;
            timeline.Append<float>(0.0f, kTo, Settings(kQuarter), [&log, &handle](const float& value) {
                log.push_back({0, value});
                if (value == kTo && handle != nullptr) {
                    handle->Cancel();
                }
            });
            AddTween(timeline, log, 1, kQuarter);
            return timeline;
        }

    }  // namespace

    TEST(TimelineSeekTest, ASeekCallsWhatAFreshEvaluateCallsFromAnyEarlierState) {
        for (const Factory factory : kFactories) {
            const Vector<float> times = TimeGrid(DurationOf(factory));
            Log log;
            Timeline timeline = factory(log);
            // Forwards, backwards and in a jumbled order: the state before a seek never matters
            Vector<float> order = times;
            for (auto it = times.rbegin(); it != times.rend(); ++it) {
                order.push_back(*it);
            }
            for (size_t i = 0; i < times.size(); ++i) {
                order.push_back(times[(i * 7) % times.size()]);
            }
            for (const float time : order) {
                bool freshFinished = false;
                const Log expected = FreshEvaluate(factory, time, freshFinished);
                log.clear();
                timeline.Seek(time);
                EXPECT_EQ(log, expected) << "time " << time;
                EXPECT_EQ(timeline.IsFinished(), freshFinished) << "time " << time;
            }
        }
    }

    TEST(TimelineSeekTest, ASeekFiresNoCallbackAndLaterOnesFireOnceAfterwards) {
        Log log;
        Timeline timeline = MakeWithCallbacks(log);
        const float duration = timeline.GetDuration();
        const auto callbacks = [&log] {
            Vector<int> ids;
            for (const auto& entry : log) {
                if (entry.first >= kCallbackBase) {
                    ids.push_back(entry.first);
                }
            }
            return ids;
        };

        // Into the second leg of the run, past every callback of the first
        for (const float time : TimeGrid(duration)) {
            timeline.Seek(time);
        }
        EXPECT_TRUE(callbacks().empty());

        log.clear();
        timeline.Seek(kQuarter + kEighth);  // after the callbacks at 0 and 0.25, before the one of the sub-timeline
        EXPECT_TRUE(callbacks().empty());
        // The sub-timeline's callback (0.5), the end callback of the forward leg (0.75) and the same one mirrored at the start of the backward leg
        timeline.Evaluate(kQuarter + kHalf + kEighth);
        EXPECT_EQ(callbacks(), (Vector<int>{kCallbackBase + 2, kCallbackBase + 3, kCallbackBase + 3}));

        log.clear();
        timeline.Evaluate(duration);
        // The rest of the backward leg: the mirrors of the callbacks at 0.5, 0.25 and 0, each once, and none of the ones fired already
        EXPECT_EQ(callbacks(), (Vector<int>{kCallbackBase + 2, kCallbackBase + 1, kCallbackBase}));
    }

    TEST(TimelineSeekTest, AdvanceAfterASeekGoesOnAsAnAdvanceFromTheStart) {
        constexpr int kStepCount = 14;  // a little past the 12 steps of the run
        // From step 1: a seek to 0 is an `Evaluate(0)`, which counts the callbacks at 0 as fired, where a run not yet started has not fired them
        for (int seekStep = 1; seekStep <= kStepCount; ++seekStep) {
            Log walkedLog;
            Timeline walked = MakeWithCallbacks(walkedLog);
            for (int step = 0; step < seekStep; ++step) {
                walked.Advance(kEighth);
            }
            walkedLog.clear();

            Log soughtLog;
            Timeline sought = MakeWithCallbacks(soughtLog);
            sought.Advance(kHalf);  // a run in progress, to be put back
            sought.Seek(static_cast<float>(seekStep) * kEighth);
            soughtLog.clear();

            for (int step = seekStep; step < kStepCount; ++step) {
                walked.Advance(kEighth);
                sought.Advance(kEighth);
            }
            EXPECT_EQ(soughtLog, walkedLog) << "seek at step " << seekStep;
            EXPECT_EQ(sought.IsFinished(), walked.IsFinished());
        }
    }

    TEST(TimelineSeekTest, ATimePastTheEndFinishesAndASeekBackRunsItAgain) {
        float value = 0.0f;
        Timeline timeline;
        timeline.Append<float>(0.0f, kTo, Settings(kOne), [&value](const float& next) { value = next; });

        timeline.Seek(kFarPastTheEnd);
        EXPECT_TRUE(timeline.IsFinished());
        EXPECT_EQ(value, kTo);

        timeline.Seek(kHalf);
        EXPECT_FALSE(timeline.IsFinished());
        EXPECT_EQ(value, kTo / 2);
        timeline.Advance(kHalf);
        EXPECT_TRUE(timeline.IsFinished());
        EXPECT_EQ(value, kTo);
    }

    TEST(TimelineSeekTest, ANaNIsIgnoredAndANegativeTimeIsZero) {
        float value = -1.0f;
        Timeline timeline;
        timeline.Append<float>(0.0f, kTo, Settings(kOne), [&value](const float& next) { value = next; });
        timeline.Seek(kHalf);
        timeline.Seek(std::numeric_limits<float>::quiet_NaN());
        EXPECT_EQ(value, kTo / 2);
        timeline.Seek(-kOne);
        EXPECT_EQ(value, 0.0f);
    }

    TEST(TimelineSeekTest, AnEndlessTimelineSeeksIntoItsRepeatsAndIgnoresAnInfiniteTime) {
        Log log;
        Timeline timeline;
        AddTween(timeline, log, 0, kOne);
        timeline.Yoyo().RepeatForever();

        timeline.Seek(kOne + kQuarter);  // the backward leg
        ASSERT_FALSE(log.empty());
        EXPECT_EQ(Back(log).second, kTo * kThreeQuarters);
        log.clear();
        timeline.Seek(std::numeric_limits<float>::infinity());
        EXPECT_TRUE(log.empty());
        timeline.Advance(kQuarter);
        EXPECT_EQ(Back(log).second, kTo * kHalf);
    }

    TEST(TimelineSeekTest, ASeekFarIntoARunWalksAFewIterationsAndLandsWhereTheWalkOfAllWould) {
        constexpr float kFarIterations = 1000.0f;
        constexpr int kCallsOfAFewIterations = 16;
        constexpr int kManyRepeats = 1'000'000;
        for (const bool endless : {true, false}) {
            int calls = 0;
            float value = 0.0f;
            Timeline timeline;
            timeline.Append<float>(0.0f, kTo, Settings(kOne), [&calls, &value](const float& v) {
                value = v;
                ++calls;
            });
            timeline.Yoyo();
            endless ? timeline.RepeatForever() : timeline.Repeat(kManyRepeats);

            // An even number of iterations walks forward, an odd one back
            for (const float iterations : {kFarIterations, kFarIterations + kOne}) {
                calls = 0;
                timeline.Seek(iterations + kQuarter);
                EXPECT_EQ(value, iterations == kFarIterations ? kTo * kQuarter : kTo * kThreeQuarters) << endless << ' ' << iterations;
                EXPECT_EQ(timeline.GetTime(), iterations + kQuarter);
                EXPECT_LE(calls, kCallsOfAFewIterations);
            }
            EXPECT_FALSE(timeline.IsFinished());
        }
    }

    TEST(TimelineSeekTest, ASeekOfAFiniteHandleSetsTheValuesTheProgressAndTheNextAdvance) {
        TweenManager tweens;
        float value = -1.0f;
        int completed = 0;
        Timeline timeline;
        timeline.Append<float>(0.0f, kTo, Settings(kOne), [&value](const float& next) { value = next; });
        const auto handle = tweens.Play(std::move(timeline), kHalf, [&completed] { ++completed; });

        EXPECT_TRUE(handle->Seek(kHalf));  // the delay is not part of the seconds
        EXPECT_EQ(value, kTo / 2);
        EXPECT_EQ(handle->GetProgress(), kHalf);
        EXPECT_EQ(handle->GetState(), TweenState::Running);

        tweens.Advance(kQuarter);  // no delay left to wait for
        EXPECT_EQ(value, kTo * kThreeQuarters);

        EXPECT_TRUE(tweens.Seek(handle, kQuarter));  // backwards
        EXPECT_EQ(value, kTo * kQuarter);
        tweens.Advance(kQuarter);
        EXPECT_EQ(value, kTo / 2);

        EXPECT_TRUE(handle->Seek(kFarPastTheEnd));
        EXPECT_EQ(value, kTo);
        EXPECT_EQ(completed, 0);  // a look, not a play
        EXPECT_FALSE(handle->IsFinished());
        tweens.Advance(kEighth);
        EXPECT_EQ(completed, 1);
        EXPECT_EQ(handle->GetState(), TweenState::Completed);

        EXPECT_FALSE(handle->Seek(0.0f));
        EXPECT_FALSE(tweens.Seek(handle, 0.0f));
    }

    TEST(TimelineSeekTest, ASeekOfAnEndlessHandleGoesOnFromTheSoughtTime) {
        TweenManager tweens;
        Log log;
        Timeline timeline;
        AddTween(timeline, log, 0, kOne);
        timeline.Yoyo().RepeatForever();
        const auto handle = tweens.Play(std::move(timeline), kHalf);

        EXPECT_TRUE(handle->Seek(kOne + kQuarter));
        EXPECT_EQ(Back(log).second, kTo * kThreeQuarters);
        EXPECT_EQ(handle->GetProgress(), 0.0f);
        tweens.Advance(kQuarter);
        EXPECT_EQ(Back(log).second, kTo / 2);
        EXPECT_FALSE(handle->Seek(std::numeric_limits<float>::infinity()));
        EXPECT_FALSE(handle->IsFinished());
        handle->Cancel();
    }

    TEST(TimelineSeekTest, OnlyAPlayedTimelineCanBeSought) {
        TweenManager tweens;
        float value = 0.0f;
        const auto started = tweens.Start<float>(0.0f, kTo, Settings(kOne), [&value](const float& next) { value = next; });
        const auto looped = tweens.Loop<float>(0.0f, kTo, Settings(kOne), [&value](const float& next) { value = next; });
        const auto delayed = tweens.Delay(kOne);
        EXPECT_FALSE(started->Seek(kHalf));
        EXPECT_FALSE(looped->Seek(kHalf));
        EXPECT_FALSE(delayed->Seek(kHalf));
        EXPECT_FALSE(tweens.Seek(IntrusivePtr<TweenHandle>(), kHalf));
        EXPECT_EQ(value, 0.0f);

        Timeline timeline;
        timeline.Append<float>(0.0f, kTo, Settings(kOne), [&value](const float& next) { value = next; });
        const auto played = tweens.Play(std::move(timeline));
        EXPECT_FALSE(played->Seek(std::numeric_limits<float>::quiet_NaN()));
        TweenManager other;
        EXPECT_FALSE(other.Seek(played, kHalf));
        played->Cancel();
        EXPECT_FALSE(played->Seek(kHalf));
    }

    TEST(TimelineSeekTest, ASetterThatCancelsStopsTheSeek) {
        TweenManager tweens;
        Log log;
        TweenHandle* raw = nullptr;
        int cancelled = 0;
        const auto handle = tweens.Play(MakeCancelling(log, raw), 0.0f, {}, [&cancelled] { ++cancelled; });
        raw = handle.Get();

        EXPECT_TRUE(handle->Seek(kHalf));
        EXPECT_EQ(cancelled, 1);
        EXPECT_TRUE(handle->IsCancelled());
        ASSERT_FALSE(log.empty());
        for (const auto& entry : log) {
            EXPECT_EQ(entry.first, 0);  // the second clip was never reached
        }
        EXPECT_EQ(tweens.GetActiveCount(), 0u);
    }

    TEST(TimelineSeekTest, ASeekFromACallbackOfTheSameRunTakesEffectAtOnce) {
        TweenManager tweens;
        float value = -1.0f;
        int seeks = 0;
        int started = 0;
        TweenHandle* raw = nullptr;
        Timeline timeline;
        timeline.Append<float>(0.0f, kTo, Settings(kOne), [&value](const float& next) { value = next; });
        timeline.InsertCallback(kHalf, [&] {
            if (seeks++ == 0) {
                // A tween started in the same walk goes to the pending list: the slots must not move under the seek
                tweens.Start<float>(0.0f, kOne, Settings(kOne), [&started](const float&) { ++started; });
                EXPECT_TRUE(raw->Seek(0.0f));
            }
        });
        const auto handle = tweens.Play(std::move(timeline));
        raw = handle.Get();

        tweens.Advance(kThreeQuarters);  // the callback at 0.5 puts the run back at 0
        EXPECT_EQ(value, 0.0f);
        EXPECT_EQ(handle->GetProgress(), 0.0f);
        EXPECT_FALSE(handle->IsFinished());

        tweens.Advance(kQuarter);
        EXPECT_EQ(value, kTo * kQuarter);
        tweens.Advance(kThreeQuarters);  // the callback fires again at 0.5 (it was not passed), seeks no more, and the run ends
        EXPECT_EQ(value, kTo);
        EXPECT_TRUE(handle->IsFinished());
        EXPECT_EQ(seeks, 2);
        EXPECT_GT(started, 0);
    }

    TEST(TimelineSeekTest, ASeekFromTheEndingStepOfARunKeepsItAlive) {
        TweenManager tweens;
        float value = -1.0f;
        int completed = 0;
        bool sought = false;
        TweenHandle* raw = nullptr;
        Timeline timeline;
        timeline.Append<float>(0.0f, kTo, Settings(kOne), [&value](const float& next) { value = next; });
        timeline.AppendCallback([&] {
            if (!sought) {
                sought = true;
                raw->Seek(kHalf);
            }
        });
        const auto handle = tweens.Play(std::move(timeline), 0.0f, [&completed] { ++completed; });
        raw = handle.Get();

        tweens.Advance(kOne);  // the step that ends the run seeks it back
        EXPECT_EQ(completed, 0);
        EXPECT_EQ(value, kTo / 2);
        tweens.Advance(kHalf);
        EXPECT_EQ(completed, 1);
        EXPECT_EQ(value, kTo);
    }

    TEST(TimelineSeekTest, ASeekFromTheSetterOfAnotherTweenWorks) {
        TweenManager tweens;
        float value = -1.0f;
        Timeline timeline;
        timeline.Append<float>(0.0f, kTo, Settings(kOne), [&value](const float& next) { value = next; });
        const auto played = tweens.Play(std::move(timeline));
        tweens.Start<float>(0.0f, kOne, Settings(kOne), [&played](const float&) { played->Seek(kQuarter); });

        tweens.Advance(kEighth);
        EXPECT_EQ(value, kTo * kQuarter);  // the seek came after the step of the played run
        EXPECT_EQ(played->GetProgress(), kQuarter);
    }

    TEST(TimelineSeekTest, ASeekAllocatesNothing) {
        TweenManager tweens;
        Log log;
        log.reserve(1024);
        Timeline timeline = MakeNestedYoyo(log);
        const float duration = timeline.GetDuration();
        const auto handle = tweens.Play(std::move(timeline));
        handle->Seek(duration);  // the first backward leg builds its order
        handle->Seek(0.0f);

        ExpectNoAllocations([&] {
            // The steps stay short of the end: a completed tween makes its slot a tombstone and the compaction grows a list
            for (float time = 0.0f; time + 2 * kGridStep < duration; time += kGridStep) {
                log.clear();
                handle->Seek(time);
                tweens.Advance(kGridStep);
            }
            handle->Seek(duration);
            handle->Seek(kQuarter);
        });
        handle->Cancel();
    }

}  // namespace BECore::Tests
