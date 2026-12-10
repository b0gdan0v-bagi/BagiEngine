// Fade and CrossFade of ClipMixer (BECore/Clips/ClipMixer): a weight that moves over time, the exact weights at the frames and the ends.

#include <BECore/Animation/Easing.h>
#include <BECore/ClipMixFixture.h>
#include <BECore/Logger/LogEvent.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <cmath>
#include <limits>

namespace BECore::Tests {

    class ClipMixFadeTest : public ClipMixFixture {
    protected:
        /// A layer that holds @p value on the speed for four seconds, at @p weight
        IntrusivePtr<ClipLayer> Hold(float value, float weight) {
            return Start(Speed(value, value, 4.0f), weight);
        }

        /// A clip that never ends, with a track of every kind
        static AnimationClip EveryKindLoop() {
            AnimationClip clip = ClipOf({FloatTrack("component/ClipProbe/speed", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)}),
                                         Track("component/ClipProbe/visible", ClipTrackKind::Bool, {FlagKey(0.0f, false), FlagKey(0.5f, true)}),
                                         Track("component/ClipProbe/tint", ClipTrackKind::Color, {TintKey(0.0f, Color{0, 0, 0, 255}), TintKey(1.0f, Color{200, 100, 40, 255})}),
                                         Track("component/ClipProbe/offset", ClipTrackKind::Vec2, {OffsetKey(0.0f, 0.0f, 0.0f), OffsetKey(1.0f, 4.0f, 8.0f)})});
            clip.loop = true;
            return clip;
        }
    };

    TEST_F(ClipMixFadeTest, ACrossFadeBlendsExactlyAtEveryFrameAndEndsOnTheIncomingSampleWithTheOutgoingLayerRemoved) {
        const auto outgoing = Hold(0.0f, 1.0f);
        const auto incoming = Hold(8.0f, 0.0f);
        Frames(1);
        EXPECT_EQ(Probe()._speed, 0.0f) << "the incoming clip has written, but at weight 0 it is not heard: its first key is not shown";

        ASSERT_TRUE(_mixer->CrossFade(_tweens, *incoming, 1.0f));
        for (int frame = 1; frame <= 4; ++frame) {
            SCOPED_TRACE(frame);
            Frames(1);
            const float rise = 0.25f * static_cast<float>(frame);
            EXPECT_EQ(incoming->GetWeight(), rise);
            EXPECT_EQ(Probe()._speed, 8.0f * rise) << "the weights of the two layers add up to 1, so this is a Lerp";
            if (frame < 4) {
                EXPECT_EQ(outgoing->GetWeight(), 1.0f - rise);
                EXPECT_TRUE(outgoing->IsAlive());
            }
        }
        EXPECT_EQ(Probe()._speed, 8.0f);
        EXPECT_FALSE(outgoing->IsAlive());
        EXPECT_EQ(_mixer->GetLayerCount(), 1U);
        EXPECT_EQ(incoming->GetWeight(), 1.0f);
    }

    TEST_F(ClipMixFadeTest, AFadeMovesTheWeightByTheEaseAndEndsExactlyOnTheTarget) {
        const auto layer = Hold(8.0f, 0.0f);
        ASSERT_TRUE(_mixer->Fade(_tweens, *layer, 1.0f, 1.0f));
        for (int frame = 1; frame <= 4; ++frame) {
            Frames(1);
            EXPECT_EQ(layer->GetWeight(), 0.25f * static_cast<float>(frame));
        }

        const auto eased = Hold(8.0f, 0.0f);
        ASSERT_TRUE(_mixer->Fade(_tweens, *eased, 0.3f, 1.0f, EaseType::QuadIn));
        Frames(2);
        EXPECT_FLOAT_EQ(eased->GetWeight(), 0.3f * Ease(EaseType::QuadIn, 0.5f));
        Frames(2);
        EXPECT_EQ(eased->GetWeight(), 0.3f);

        const auto overshoot = Hold(8.0f, 0.0f);
        ASSERT_TRUE(_mixer->Fade(_tweens, *overshoot, 1.0f, 1.0f, EaseType::BackOut));
        for (int frame = 0; frame < 4; ++frame) {
            Frames(1);
            EXPECT_GE(overshoot->GetWeight(), 0.0f);
            EXPECT_LE(overshoot->GetWeight(), 1.0f) << "an easing that overshoots never leaves 0..1";
        }
        EXPECT_EQ(overshoot->GetWeight(), 1.0f);
    }

    TEST_F(ClipMixFadeTest, AFadeToTheSameValueRunsAndEndsThere) {
        const auto layer = Hold(8.0f, 0.5f);
        ASSERT_TRUE(_mixer->Fade(_tweens, *layer, 0.5f, 0.5f));
        Frames(1);
        EXPECT_EQ(layer->GetWeight(), 0.5f);
        EXPECT_EQ(_tweens.GetActiveCount(), 2U);
        Frames(1);
        EXPECT_EQ(_tweens.GetActiveCount(), 1U);
    }

    TEST_F(ClipMixFadeTest, NoSecondsIsAWeightAtOnceAndARefusedTargetChangesNothing) {
        const auto layer = Hold(8.0f, 0.0f);
        for (const float seconds : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() * -1.0f}) {
            EXPECT_TRUE(_mixer->Fade(_tweens, *layer, 0.5f, seconds));
            EXPECT_EQ(layer->GetWeight(), 0.5f);
            EXPECT_TRUE(_mixer->SetWeight(*layer, 0.0f));
        }
        EXPECT_EQ(_tweens.GetActiveCount(), 1U) << "only the clip runs: no fade was made";

        EXPECT_FALSE(_mixer->Fade(_tweens, *layer, 1.5f, 1.0f));
        EXPECT_FALSE(_mixer->Fade(_tweens, *layer, -0.5f, 1.0f));
        EXPECT_FALSE(_mixer->Fade(_tweens, *layer, std::numeric_limits<float>::quiet_NaN(), 1.0f));
        EXPECT_FALSE(_mixer->Fade(_tweens, *layer, 0.5f, 1.0f, EaseType::Linear, true)) << "removing at the end needs a target of 0";
        EXPECT_EQ(layer->GetWeight(), 0.0f);
        EXPECT_EQ(_tweens.GetActiveCount(), 1U);

        _mixer->Remove(*layer);
        EXPECT_FALSE(_mixer->Fade(_tweens, *layer, 0.5f, 1.0f));
    }

    TEST_F(ClipMixFadeTest, ASecondFadeTakesOverFromWhereTheFirstStood) {
        const auto layer = Hold(8.0f, 0.0f);
        ASSERT_TRUE(_mixer->Fade(_tweens, *layer, 1.0f, 1.0f));
        Frames(2);
        ASSERT_EQ(layer->GetWeight(), 0.5f);
        ASSERT_TRUE(_mixer->Fade(_tweens, *layer, 0.0f, 1.0f));
        EXPECT_EQ(_tweens.GetActiveCount(), 2U) << "the first fade is cancelled";
        Frames(1);
        EXPECT_EQ(layer->GetWeight(), 0.375f);
        Frames(3);
        EXPECT_EQ(layer->GetWeight(), 0.0f);
    }

    TEST_F(ClipMixFadeTest, AFadeThatRemovesAtItsEndRemovesAtItsEndAndNotWhenALaterWeightCancelledIt) {
        const auto removed = Hold(8.0f, 1.0f);
        const auto kept = Hold(8.0f, 1.0f);
        ASSERT_TRUE(_mixer->Fade(_tweens, *removed, 0.0f, 1.0f, EaseType::Linear, true));
        ASSERT_TRUE(_mixer->Fade(_tweens, *kept, 0.0f, 1.0f, EaseType::Linear, true));
        Frames(2);
        EXPECT_TRUE(_mixer->SetWeight(*kept, 0.5f));
        Frames(2);
        EXPECT_FALSE(removed->IsAlive());
        EXPECT_TRUE(kept->IsAlive());
        EXPECT_EQ(kept->GetWeight(), 0.5f);
        EXPECT_EQ(_mixer->GetLayerCount(), 1U);
        Frames(4);
        EXPECT_TRUE(kept->IsAlive());
        EXPECT_EQ(kept->GetWeight(), 0.5f);

        const auto replaced = Hold(8.0f, 1.0f);
        ASSERT_TRUE(_mixer->Fade(_tweens, *replaced, 0.0f, 1.0f, EaseType::Linear, true));
        ASSERT_TRUE(_mixer->Fade(_tweens, *replaced, 0.25f, 1.0f));
        Frames(5);
        EXPECT_TRUE(replaced->IsAlive()) << "the later fade has no removal";
        EXPECT_EQ(replaced->GetWeight(), 0.25f);
    }

    TEST_F(ClipMixFadeTest, ACrossFadeOfNoSecondsRemovesTheOthersAndTakesTheIncomingToOne) {
        const auto first = Hold(0.0f, 1.0f);
        const auto second = Hold(4.0f, 0.5f);
        const auto incoming = Hold(8.0f, 0.0f);
        Frames(1);
        EXPECT_TRUE(_mixer->CrossFade(_tweens, *incoming, 0.0f));
        EXPECT_FALSE(first->IsAlive());
        EXPECT_FALSE(second->IsAlive());
        EXPECT_EQ(incoming->GetWeight(), 1.0f);
        EXPECT_EQ(_mixer->GetLayerCount(), 1U);
        EXPECT_EQ(Probe()._speed, 8.0f);
    }

    TEST_F(ClipMixFadeTest, ACrossFadeThatStartsWhileAnotherRunsFadesTheMiddleLayerOutAndKeepsTheWeightsInRange) {
        const auto first = Hold(0.0f, 1.0f);
        const auto middle = Hold(4.0f, 0.0f);
        const auto last = Hold(8.0f, 0.0f);
        ASSERT_TRUE(_mixer->CrossFade(_tweens, *middle, 1.0f));
        Frames(2);
        ASSERT_EQ(first->GetWeight(), 0.5f);
        ASSERT_EQ(middle->GetWeight(), 0.5f);

        ASSERT_TRUE(_mixer->CrossFade(_tweens, *last, 1.0f));
        for (int frame = 1; frame <= 4; ++frame) {
            SCOPED_TRACE(frame);
            Frames(1);
            float sum = 0.0f;
            for (const auto& layer : {first, middle, last}) {
                if (layer->IsAlive()) {
                    EXPECT_GE(layer->GetWeight(), 0.0f);
                    EXPECT_LE(layer->GetWeight(), 1.0f);
                    sum += layer->GetWeight();
                }
            }
            if (frame < 4) {
                EXPECT_EQ(sum, 1.0f);
            }
        }
        EXPECT_FALSE(first->IsAlive());
        EXPECT_FALSE(middle->IsAlive());
        EXPECT_EQ(last->GetWeight(), 1.0f);
        EXPECT_EQ(_mixer->GetLayerCount(), 1U);
        EXPECT_EQ(Probe()._speed, 8.0f);
    }

    TEST_F(ClipMixFadeTest, TheNinthLayerIsRefusedWithOneLoggedErrorAndNothingIsStarted) {
        Vector<IntrusivePtr<ClipLayer>> layers;
        for (size_t index = 0; index < ClipMixer::kMaxLayers; ++index) {
            layers.push_back(Hold(1.0f, 0.0f));
            ASSERT_TRUE(layers.back());
        }
        const size_t running = _tweens.GetActiveCount();
        const LogRecorder log;
        EXPECT_EQ(_mixer->Play(_tweens, *_node, Speed(0.0f, 1.0f), {.name = "NinthClip"}, 0.5f), nullptr);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'NinthClip'", "8 layers"}), 1U);
        EXPECT_EQ(_mixer->GetLayerCount(), ClipMixer::kMaxLayers);
        EXPECT_EQ(_tweens.GetActiveCount(), running);

        _mixer->Remove(*layers.front());
        EXPECT_TRUE(Hold(1.0f, 0.0f));
    }

    TEST_F(ClipMixFadeTest, AFadeOfALayerWhoseClipHasFinishedStillWorks) {
        const auto ended = Start(Speed(8.0f, 8.0f, 0.25f), 0.5f);
        const auto steady = Hold(0.0f, 0.5f);
        Frames(2);
        ASSERT_TRUE(ended->GetHandle()->IsFinished());
        ASSERT_EQ(Probe()._speed, 4.0f) << "the finished layer keeps its last key";
        ASSERT_TRUE(_mixer->Fade(_tweens, *ended, 0.0f, 1.0f));
        Frames(4);
        EXPECT_EQ(ended->GetWeight(), 0.0f);
        EXPECT_EQ(Probe()._speed, 0.0f);
    }

    TEST_F(ClipMixFadeTest, ARemoveOrAClearDuringAFadeLeavesNoTweenRunning) {
        const auto first = Hold(8.0f, 1.0f);
        const auto second = Hold(0.0f, 0.0f);
        ASSERT_TRUE(_mixer->CrossFade(_tweens, *second, 1.0f));
        ASSERT_EQ(_tweens.GetActiveCount(), 4U);
        Frames(1);
        _mixer->Remove(*first);
        EXPECT_EQ(_tweens.GetActiveCount(), 2U) << "the clip and the fade of the layer are gone";
        _mixer->Clear();
        EXPECT_EQ(_tweens.GetActiveCount(), 0U);
        Frames(2);
        EXPECT_EQ(second->GetWeight(), 0.25f) << "the weight stands where it was cancelled";
    }

    TEST_F(ClipMixFadeTest, ADroppedMixerCancelsItsFades) {
        {
            const IntrusivePtr<ClipMixer> mixer = New<ClipMixer>();
            const auto layer = mixer->Play(_tweens, *_node, Speed(8.0f, 8.0f, 4.0f), {}, 0.0f);
            ASSERT_TRUE(mixer->Fade(_tweens, *layer, 1.0f, 1.0f));
            ASSERT_EQ(_tweens.GetActiveCount(), 2U);
        }
        EXPECT_EQ(_tweens.GetActiveCount(), 0U);
        Frames(2);
    }

    TEST_F(ClipMixFadeTest, AFadeIsGameTimeAndTheSpeedOfTheClipDoesNotScaleIt) {
        const auto layer = Hold(8.0f, 0.0f);
        ASSERT_TRUE(layer->GetHandle()->SetSpeed(2.0f));
        ASSERT_TRUE(_mixer->Fade(_tweens, *layer, 1.0f, 1.0f));
        Frames(2);
        EXPECT_EQ(layer->GetWeight(), 0.5f);
    }

    TEST_F(ClipMixFadeTest, ACancelAllOfTheManagerLeavesTheLayersAndTheWeightsWhereTheyStood) {
        const auto layer = Hold(8.0f, 0.0f);
        ASSERT_TRUE(_mixer->Fade(_tweens, *layer, 1.0f, 1.0f));
        Frames(2);
        _tweens.CancelAll();
        Frames(2);
        EXPECT_EQ(layer->GetWeight(), 0.5f);
        EXPECT_TRUE(layer->IsAlive());
        EXPECT_TRUE(_mixer->SetWeight(*layer, 1.0f));
    }

    TEST_F(ClipMixFadeTest, AFadeAndTwoClipsAllocateNothingPerFrame) {
        Probe().recording = false;
        const auto first = Start(EveryKindLoop(), 1.0f);
        const auto second = Start(EveryKindLoop(), 0.0f);
        ASSERT_TRUE(_mixer->CrossFade(_tweens, *second, 2.0f));
        Frames(1);
        ExpectNoAllocations([&] { Frames(6); });
    }

}  // namespace BECore::Tests
