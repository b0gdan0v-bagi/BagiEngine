// ClipMixer (BECore/Clips/ClipMixer): the blend of several clips on one field, the weights, the removal of a layer and what a layer holds.

#include <BECore/ClipMixFixture.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <cmath>
#include <limits>

namespace BECore::Tests {

    namespace {

        /// A track of every kind over `ClipProbe`, one second long (as the plain player's tests have)
        AnimationClip EveryKind() {
            return ClipOf({FloatTrack("component/ClipProbe/speed", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)}),
                           Track("component/ClipProbe/visible", ClipTrackKind::Bool, {FlagKey(0.0f, false), FlagKey(0.5f, true)}),
                           Track("component/ClipProbe/tint", ClipTrackKind::Color, {TintKey(0.0f, Color{0, 0, 0, 255}), TintKey(1.0f, Color{200, 100, 40, 255})}),
                           Track("component/ClipProbe/offset", ClipTrackKind::Vec2, {OffsetKey(0.0f, 0.0f, 0.0f), OffsetKey(1.0f, 4.0f, 8.0f)})});
        }

        AnimationClip Tint(Color color, float seconds = 1.0f) {
            return ClipOf({Track("component/ClipProbe/tint", ClipTrackKind::Color, {TintKey(0.0f, color), TintKey(seconds, color)})});
        }

        AnimationClip Visible(bool on, float seconds = 1.0f) {
            return ClipOf({Track("component/ClipProbe/visible", ClipTrackKind::Bool, {FlagKey(0.0f, on), FlagKey(seconds, on)})});
        }

        AnimationClip Offset(float x, float y, float seconds = 1.0f) {
            return ClipOf({Track("component/ClipProbe/offset", ClipTrackKind::Vec2, {OffsetKey(0.0f, x, y), OffsetKey(seconds, x, y)})});
        }

        bool SameColor(const Color& left, const Color& right) {
            return left.r == right.r && left.g == right.g && left.b == right.b && left.a == right.a;
        }

    }  // namespace

    class ClipMixTest : public ClipMixFixture {};

    TEST_F(ClipMixTest, OneLayerAtFullWeightWritesWhatThePlainPlayerWritesFrameByFrame) {
        const IntrusivePtr<SceneNode> reference = ProbeNode("Reference");
        TweenManager plainTweens;
        const auto plain = PlayClip(plainTweens, *reference, EveryKind());
        const auto layer = Start(EveryKind(), 1.0f);
        ASSERT_TRUE(layer);

        const auto expectSame = [&] {
            const ClipProbe& mixed = Probe();
            const ClipProbe& direct = Probe(reference);
            EXPECT_EQ(mixed._speed, direct._speed);
            EXPECT_EQ(mixed._visible, direct._visible);
            EXPECT_TRUE(SameColor(mixed._tint, direct._tint));
            EXPECT_EQ(mixed._offset.x, direct._offset.x);
            EXPECT_EQ(mixed._offset.y, direct._offset.y);
            EXPECT_EQ(mixed.written.size(), direct.written.size());
        };
        for (int frame = 0; frame < 3; ++frame) {
            _tweens.Advance(kFrame);
            plainTweens.Advance(kFrame);
            SCOPED_TRACE(frame);
            expectSame();
        }
        EXPECT_TRUE(layer->GetHandle()->Seek(0.5f));
        EXPECT_TRUE(plain->Seek(0.5f));
        expectSame();
        EXPECT_TRUE(layer->GetHandle()->Seek(0.25f));
        EXPECT_TRUE(plain->Seek(0.25f));
        expectSame();
        EXPECT_EQ(Probe()._speed, 2.0f);
    }

    TEST_F(ClipMixTest, OneLayerBelowFullWeightWritesItsSampleExactly) {
        const auto layer = Start(Speed(0.0f, 8.0f), 0.25f);
        Frames(1);
        EXPECT_EQ(Probe()._speed, 2.0f) << "a lone layer is not divided by its own weight";
        EXPECT_EQ(layer->GetWeight(), 0.25f);
        EXPECT_TRUE(layer->IsAlive());
    }

    TEST_F(ClipMixTest, TwoLayersWriteTheMeanWeightedByTheirWeightsWhicheverStartedFirst) {
        // The first layer is at 2 after one frame, the second holds 16
        const AnimationClip ramp = Speed(0.0f, 8.0f);
        const AnimationClip steady = Speed(16.0f, 16.0f, 4.0f);
        const struct {
            float first;
            float second;
            float expected;
        } cases[] = {{0.5f, 0.5f, 9.0f}, {0.75f, 0.25f, 5.5f}, {0.25f, 0.75f, 12.5f}};  // `first` is the weight of the ramp, `second` of the steady clip
        for (const auto& item : cases) {
            for (const bool rampFirst : {true, false}) {
                SCOPED_TRACE(item.first);
                const IntrusivePtr<SceneNode> node = ProbeNode("Mixed");
                TweenManager tweens;
                ClipMixer mixer;
                const auto one = mixer.Play(tweens, *node, rampFirst ? ramp : steady, {}, rampFirst ? item.first : item.second);
                const auto two = mixer.Play(tweens, *node, rampFirst ? steady : ramp, {}, rampFirst ? item.second : item.first);
                tweens.Advance(kFrame);
                EXPECT_EQ(Probe(node)._speed, item.expected);
                mixer.Clear();
            }
        }
    }

    TEST_F(ClipMixTest, WeightsThatDoNotAddUpToOneAreNormalized) {
        const IntrusivePtr<SceneNode> other = ProbeNode("Other");
        ClipMixer second;
        const auto halfRamp = Start(Speed(0.0f, 8.0f), 0.5f);
        const auto halfSteady = Start(Speed(16.0f, 16.0f, 4.0f), 0.5f);
        const auto wholeRamp = second.Play(_tweens, *other, Speed(0.0f, 8.0f), {}, 1.0f);
        const auto wholeSteady = second.Play(_tweens, *other, Speed(16.0f, 16.0f, 4.0f), {}, 1.0f);
        Frames(1);
        EXPECT_EQ(Probe()._speed, 9.0f);
        EXPECT_EQ(Probe(other)._speed, 9.0f);
        second.Clear();
    }

    TEST_F(ClipMixTest, ALayerOfWeightZeroWritesNothingAndTheFieldKeepsItsValue) {
        Probe()._speed = 7.0f;
        const auto layer = Start(Speed(0.0f, 8.0f), 0.0f);
        Frames(2);
        EXPECT_EQ(Probe()._speed, 7.0f);
        EXPECT_TRUE(Probe().written.empty());

        EXPECT_TRUE(_mixer->SetWeight(*layer, 1.0f));
        EXPECT_EQ(Probe()._speed, 4.0f) << "the value the clip sampled meanwhile is written at once";
        EXPECT_TRUE(_mixer->SetWeight(*layer, 0.0f));
        EXPECT_EQ(Probe()._speed, 4.0f) << "no layer counts: nothing is written";
    }

    TEST_F(ClipMixTest, ALayerThatHasNotWrittenYetIsNotAContributor) {
        const auto first = Start(Speed(0.0f, 8.0f), 0.5f);
        const auto delayed = Start(Speed(16.0f, 16.0f, 4.0f), 0.5f, {.delay = 0.5f});
        Frames(1);
        EXPECT_EQ(Probe()._speed, 2.0f) << "the delayed layer has no sample, so the first one is not halved";
        Frames(1);
        EXPECT_EQ(Probe()._speed, (4.0f + 16.0f) * 0.5f) << "the delayed layer starts counting with its first write";
    }

    TEST_F(ClipMixTest, AFinishedLayerKeepsContributingItsLastKeyUntilItIsRemoved) {
        const auto ended = Start(Speed(0.0f, 8.0f), 0.5f);
        const auto steady = Start(Speed(16.0f, 16.0f, 4.0f), 0.5f);
        Frames(6);
        ASSERT_TRUE(ended->GetHandle()->IsFinished());
        EXPECT_TRUE(ended->IsAlive());
        EXPECT_EQ(Probe()._speed, 12.0f);
        _mixer->Remove(*ended);
        EXPECT_EQ(Probe()._speed, 16.0f);
    }

    TEST_F(ClipMixTest, Vec2IsTheWeightedMeanPerComponent) {
        const auto first = Start(Offset(0.0f, 8.0f), 0.75f);
        const auto second = Start(Offset(8.0f, 0.0f), 0.25f);
        Frames(1);
        EXPECT_EQ(Probe()._offset.x, 2.0f);
        EXPECT_EQ(Probe()._offset.y, 6.0f);
    }

    TEST_F(ClipMixTest, ColorIsTheWeightedMeanPerChannelRoundedToTheNearestAndNeverWraps) {
        const auto black = Start(Tint(Color{0, 0, 0, 255}), 0.5f);
        const auto white = Start(Tint(Color{255, 255, 255, 255}), 0.5f);
        Frames(1);
        EXPECT_TRUE(SameColor(Probe()._tint, Color{128, 128, 128, 255})) << "127.5 rounds up";

        const auto one = Start(Tint(Color{1, 0, 255, 255}), 0.5f);
        EXPECT_TRUE(_mixer->SetWeight(*black, 0.0f));
        EXPECT_TRUE(_mixer->SetWeight(*white, 0.0f));
        const auto zero = Start(Tint(Color{0, 255, 255, 255}), 0.5f);
        Frames(1);
        EXPECT_TRUE(SameColor(Probe()._tint, Color{1, 128, 255, 255})) << "0.5 rounds away from zero, and 255 stays 255 however the weights add";
    }

    TEST_F(ClipMixTest, ABoolTakesTheValueOfTheHeaviestAndATieGoesToTheLaterLayer) {
        {
            const auto on = Start(Visible(true), 0.75f);
            const auto off = Start(Visible(false), 0.25f);
            Frames(1);
            EXPECT_TRUE(Probe()._visible);
            EXPECT_TRUE(_mixer->SetWeight(*on, 0.25f));
            EXPECT_TRUE(_mixer->SetWeight(*off, 0.75f));
            EXPECT_FALSE(Probe()._visible);
            EXPECT_TRUE(_mixer->SetWeight(*on, 0.5f));
            EXPECT_TRUE(_mixer->SetWeight(*off, 0.5f));
            EXPECT_FALSE(Probe()._visible) << "a tie: the layer started later";
            _mixer->Clear();
        }
        const auto off = Start(Visible(false), 0.5f);
        const auto on = Start(Visible(true), 0.5f);
        Frames(1);
        EXPECT_TRUE(Probe()._visible);
    }

    TEST_F(ClipMixTest, LayersOfDifferentFieldsDoNotTouchEachOther) {
        const auto speed = Start(Speed(0.0f, 8.0f), 0.25f);
        const auto bounded = Start(Ramp("component/ClipProbe/bounded", 0.0f, 8.0f), 0.5f);
        Frames(1);
        EXPECT_EQ(Probe()._speed, 2.0f);
        EXPECT_EQ(Probe()._bounded, 2.0f);
        EXPECT_TRUE(_mixer->SetWeight(*speed, 1.0f));
        EXPECT_EQ(Probe()._bounded, 2.0f);
    }

    TEST_F(ClipMixTest, TwoPathsToOneFieldAreOneChannelAndOneLayerThatNamesAFieldTwiceHasOneVote) {
        const IntrusivePtr<SceneNode> child = ProbeNode("Child");
        // `child/..` from the root and the same field named from the child itself are one field
        const auto fromRoot = _mixer->Play(_tweens, *_root, Ramp("child/Child/component/ClipProbe/speed", 0.0f, 8.0f), {}, 0.5f);
        const auto fromChild = _mixer->Play(_tweens, *child, Ramp("component/ClipProbe/speed", 16.0f, 16.0f, 4.0f), {}, 0.5f);
        Frames(1);
        EXPECT_EQ(Probe(child)._speed, 9.0f);

        // One layer, two tracks on one field: the later track of the clip wins, and the layer is not counted twice
        const auto twice =
            Start(ClipOf({FloatTrack("component/ClipProbe/speed", {Key(0.0f, 4.0f), Key(1.0f, 4.0f)}), FloatTrack("component/ClipProbe/speed", {Key(0.0f, 8.0f), Key(1.0f, 8.0f)})}), 0.5f);
        const auto other = Start(Speed(0.0f, 0.0f), 0.5f);
        Frames(1);
        EXPECT_EQ(Probe()._speed, 4.0f);
    }

    TEST_F(ClipMixTest, ThePlainRulesOfAFieldHold) {
        const LogRecorder log;
        ClipBindReport report;
        AnimationClip clip = ClipOf({FloatTrack("component/ClipProbe/locked", {Key(0.0f, 1.0f), Key(1.0f, 2.0f)}), FloatTrack("component/ClipProbe/ghost", {Key(0.0f, 1.0f), Key(1.0f, 2.0f)}),
                                     FloatTrack("component/ClipProbe/bounded", {Key(0.0f, 0.0f), Key(1.0f, 20.0f)})});
        const auto layer = _mixer->Play(_tweens, *_node, clip, {.name = "MixClip"}, 1.0f, &report);
        LogEvent::Flush();
        EXPECT_EQ(report.resolved, 1U);
        EXPECT_EQ(report.skipped, 2U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'MixClip'", "track 0 ('component/ClipProbe/locked')", "readonly"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'MixClip'", "track 1 ('component/ClipProbe/ghost')"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'MixClip'"}), 2U);

        Frames(1);
        EXPECT_EQ(Probe()._bounded, 5.0f);
        Frames(3);
        EXPECT_EQ(Probe()._bounded, 10.0f) << "past its range the write is refused and the field keeps what it had";
        EXPECT_EQ(Probe()._locked, 0.0f);
    }

    TEST_F(ClipMixTest, ALayerWithNoResolvedTrackCompletesAtOnceAndNeverCounts) {
        const auto other = Start(Speed(16.0f, 16.0f, 4.0f), 0.5f);
        bool completed = false;
        ClipBindReport report;
        const LogRecorder log;
        const auto empty =
            _mixer->Play(_tweens, *_node, ClipOf({FloatTrack("component/ClipProbe/ghost", {Key(0.0f, 1.0f), Key(1.0f, 2.0f)})}), {.onComplete = [&] { completed = true; }}, 0.5f, &report);
        ASSERT_TRUE(empty);
        EXPECT_EQ(report.resolved, 0U);
        Frames(1);
        EXPECT_TRUE(completed);
        EXPECT_EQ(Probe()._speed, 16.0f);
        EXPECT_EQ(_mixer->GetLayerCount(), 2U);
    }

    TEST_F(ClipMixTest, SetWeightRewritesTheFieldAtOnceAndRefusesWhatIsNotAWeight) {
        const auto first = Start(Speed(0.0f, 8.0f), 0.5f);
        const auto second = Start(Speed(16.0f, 16.0f, 4.0f), 0.5f);
        Frames(1);
        ASSERT_EQ(Probe()._speed, 9.0f);
        EXPECT_TRUE(_mixer->SetWeight(*first, 0.75f));
        EXPECT_EQ(Probe()._speed, (0.75f * 2.0f + 0.5f * 16.0f) / 1.25f);

        const size_t writes = Probe().written.size();
        for (const float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -0.25f, 1.25f}) {
            EXPECT_FALSE(_mixer->SetWeight(*first, bad));
        }
        EXPECT_EQ(first->GetWeight(), 0.75f);
        EXPECT_EQ(Probe().written.size(), writes);

        EXPECT_EQ(Start(Speed(0.0f, 1.0f), std::numeric_limits<float>::quiet_NaN()), nullptr);
        EXPECT_EQ(Start(Speed(0.0f, 1.0f), 1.25f), nullptr);
        EXPECT_EQ(_mixer->GetLayerCount(), 2U) << "a refused play starts nothing";
        EXPECT_EQ(_tweens.GetActiveCount(), 2U);
    }

    TEST_F(ClipMixTest, RemoveLeavesTheBlendOfTheOthersAndTheValueWhenNoneIsLeft) {
        const auto first = Start(Speed(0.0f, 8.0f), 0.5f);
        const auto second = Start(Speed(16.0f, 16.0f, 4.0f), 0.25f);
        const auto third = Start(Speed(0.0f, 0.0f, 4.0f), 0.25f);
        Frames(1);
        ASSERT_EQ(Probe()._speed, 0.5f * 2.0f + 0.25f * 16.0f);

        _mixer->Remove(*second);
        EXPECT_EQ(Probe()._speed, (0.5f * 2.0f) / 0.75f);
        EXPECT_FALSE(second->IsAlive());
        EXPECT_TRUE(second->GetHandle()->IsCancelled());
        EXPECT_EQ(_mixer->GetLayerCount(), 2U);
        EXPECT_FALSE(_mixer->SetWeight(*second, 1.0f)) << "a removed layer takes no weight";

        _mixer->Remove(*first);
        _mixer->Remove(*third);
        EXPECT_EQ(_mixer->GetLayerCount(), 0U);
        EXPECT_EQ(Probe()._speed, 0.0f) << "the last write stands: the third layer's value";
        const size_t writes = Probe().written.size();
        Frames(2);
        EXPECT_EQ(Probe().written.size(), writes) << "nothing of a removed layer plays";
        _mixer->Remove(*first);
    }

    TEST_F(ClipMixTest, ASeekOfOneLayersHandleRecomputesTheField) {
        const auto first = Start(Speed(0.0f, 8.0f), 0.5f);
        const auto second = Start(Speed(16.0f, 16.0f, 4.0f), 0.5f);
        Frames(2);
        ASSERT_EQ(Probe()._speed, 10.0f);
        EXPECT_TRUE(first->GetHandle()->Seek(0.25f));
        EXPECT_EQ(Probe()._speed, 9.0f);
        EXPECT_TRUE(first->GetHandle()->Seek(1.0f));
        EXPECT_EQ(Probe()._speed, 12.0f);
    }

    TEST_F(ClipMixTest, AComponentRemovedOrANodeDestroyedMidPlayIsWrittenToHarmlessly) {
        IntrusivePtr<SceneNode> node = ProbeNode("Gone");
        node->AddComponent(New<TransformComponent>());
        const IntrusivePtr<ClipProbe> probe = node->GetComponent<ClipProbe>();
        const IntrusivePtr<TransformComponent> transform = node->GetComponent<TransformComponent>();
        const auto layer = _mixer->Play(
            _tweens, *node, ClipOf({FloatTrack("component/ClipProbe/speed", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)}), FloatTrack("component/TransformComponent/x", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)})}), {},
            1.0f);
        Frames(1);
        node->RemoveComponent(PoolString::Intern(ClipProbe::GetStaticTypeName()));
        Frames(1);
        EXPECT_EQ(probe->_speed, 4.0f) << "the mixer still holds the component it bound";
        _root->RemoveChild(node.Get());
        node.Reset();
        Frames(1);
        EXPECT_EQ(probe->_speed, 6.0f);
        EXPECT_EQ(transform->GetPosition2D().x, 6.0f);
    }

    TEST_F(ClipMixTest, ClearCancelsEveryLayerKeepsTheValuesAndFreesTheComponentsItHeld) {
        const IntrusivePtr<SceneNode> node = ProbeNode("Held");
        const IntrusivePtr<ClipProbe> probe = node->GetComponent<ClipProbe>();
        const auto first = _mixer->Play(_tweens, *node, Speed(0.0f, 8.0f), {}, 0.5f);
        const auto second = _mixer->Play(_tweens, *node, Speed(16.0f, 16.0f, 4.0f), {}, 0.5f);
        Frames(1);
        ASSERT_EQ(probe->_speed, 9.0f);
        ASSERT_GT(probe->GetRefCount(), 1);

        _mixer->Clear();
        EXPECT_EQ(_mixer->GetLayerCount(), 0U);
        EXPECT_FALSE(first->IsAlive());
        EXPECT_TRUE(second->GetHandle()->IsCancelled());
        EXPECT_EQ(probe->_speed, 9.0f);
        EXPECT_EQ(_tweens.GetActiveCount(), 0U);
        // The node still holds one reference and this test one; the mixer's channels and the setters of the clips held the rest
        EXPECT_EQ(probe->GetRefCount(), 2);
        Frames(1);
        EXPECT_EQ(probe->_speed, 9.0f);
    }

    TEST_F(ClipMixTest, ADroppedMixerCancelsItsLayersAndFreesTheComponents) {
        const IntrusivePtr<SceneNode> node = ProbeNode("Held");
        const IntrusivePtr<ClipProbe> probe = node->GetComponent<ClipProbe>();
        {
            const IntrusivePtr<ClipMixer> mixer = New<ClipMixer>();
            const auto layer = mixer->Play(_tweens, *node, Speed(0.0f, 8.0f), {}, 1.0f);
            Frames(1);
            ASSERT_EQ(probe->_speed, 2.0f);
        }
        EXPECT_EQ(_tweens.GetActiveCount(), 0U);
        EXPECT_EQ(probe->GetRefCount(), 2);
    }

    TEST_F(ClipMixTest, ANodeOfTheMixersOwnerCanBeAClipTargetWhenTheOwnerClearsTheMixer) {
        // The owner is a component that holds the mixer and is the target of one of its clips: owner -> mixer -> channel -> owner
        const IntrusivePtr<SceneNode> node = ProbeNode("Owner");
        IntrusivePtr<ClipProbe> owner = node->GetComponent<ClipProbe>();
        IntrusivePtr<ClipMixer> mixer = New<ClipMixer>();
        const auto layer = mixer->Play(_tweens, *node, Speed(0.0f, 8.0f), {}, 1.0f);
        Frames(1);
        const int held = owner->GetRefCount();
        EXPECT_GT(held, 2);
        mixer->Clear();
        EXPECT_EQ(owner->GetRefCount(), 2) << "the clear breaks the cycle";
    }

    TEST_F(ClipMixTest, ARemovalOrAClearFromInsideAWriteWaitsForTheEndOfTheWrite) {
        const IntrusivePtr<SceneNode> node = ProbeNode("Reentrant");
        const IntrusivePtr<ClipProbe> probe = node->GetComponent<ClipProbe>();
        const auto first = _mixer->Play(_tweens, *node, Speed(0.0f, 8.0f), {}, 0.5f);
        const auto second = _mixer->Play(_tweens, *node, Speed(16.0f, 16.0f, 4.0f), {}, 0.5f);
        Frames(1);

        // A weight change, a removal and a play from the listener of a write: nothing crashes, the state is the one the calls left
        bool once = true;
        probe->onWritten = [&] {
            if (!once) {
                return;
            }
            once = false;
            EXPECT_TRUE(_mixer->SetWeight(*first, 0.25f));
            _mixer->Remove(*second);
            EXPECT_FALSE(second->IsAlive());
            EXPECT_EQ(_mixer->GetLayerCount(), 1U);
        };
        Frames(1);
        EXPECT_EQ(_mixer->GetLayerCount(), 1U);
        EXPECT_EQ(probe->_speed, 4.0f) << "the second layer no longer counts, the first is alone: its sample";
        Frames(1);
        EXPECT_EQ(probe->_speed, 6.0f);

        once = true;
        probe->onWritten = [&] {
            if (!once) {
                return;
            }
            once = false;
            _mixer->Clear();
        };
        Frames(1);
        EXPECT_EQ(_mixer->GetLayerCount(), 0U);
        EXPECT_FALSE(first->IsAlive());
        probe->onWritten = {};
        EXPECT_EQ(probe->GetRefCount(), 2);
        Frames(1);
        EXPECT_EQ(probe->_speed, 8.0f) << "nothing writes after the clear";
    }

    TEST_F(ClipMixTest, ARemovalFromTheCancelCallbackOfAClipIsSafe) {
        const IntrusivePtr<SceneNode> node = ProbeNode("Callback");
        IntrusivePtr<ClipLayer> layer;
        layer = _mixer->Play(_tweens, *node, Speed(0.0f, 8.0f),
                             {.onCancel =
                                  [&] {
                                      _mixer->Remove(*layer);
                                      _mixer->Clear();
                                  }},
                             1.0f);
        Frames(1);
        _mixer->Remove(*layer);
        EXPECT_EQ(_mixer->GetLayerCount(), 0U);
    }

    TEST_F(ClipMixTest, PlayingAdvancingSeekingAndRemovingLayersOnSharedFieldsAllocateNothing) {
        const IntrusivePtr<SceneNode> node = ProbeNode("Measured");
        Probe(node).recording = false;
        AnimationClip loop = EveryKind();
        loop.loop = true;
        loop.yoyo = true;
        const auto first = _mixer->Play(_tweens, *node, loop, {}, 0.5f);
        const auto second = _mixer->Play(_tweens, *node, loop, {}, 0.25f);
        const auto third = _mixer->Play(_tweens, *node, Speed(16.0f, 16.0f, 8.0f), {}, 0.25f);
        // The timeline makes the order of its first backward leg once, when it first runs one
        EXPECT_TRUE(first->GetHandle()->Seek(1.5f));
        EXPECT_TRUE(second->GetHandle()->Seek(1.5f));
        Frames(1);

        ExpectNoAllocations([&] {
            for (int frame = 0; frame < 16; ++frame) {
                _tweens.Advance(kFrame);
            }
            EXPECT_TRUE(first->GetHandle()->Seek(0.5f));
            EXPECT_TRUE(second->GetHandle()->Seek(0.25f));
            EXPECT_TRUE(_mixer->SetWeight(*first, 0.25f));
            EXPECT_TRUE(_mixer->SetWeight(*third, 0.0f));
            _mixer->Remove(*second);
            _mixer->Remove(*first);
        });
    }

}  // namespace BECore::Tests
