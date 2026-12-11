// The named events of an AnimationClip (BECore/Clips/ClipBinder): when one fires through PlayClip and through a layer of a ClipMixer, and when it must not.

#include <BECore/Animation/ScopedTween.h>
#include <BECore/ClipMixFixture.h>
#include <BECore/Clips/ClipEvents.h>
#include <BECore/Clips/ClipPlayer.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Events/SubscriptionHolder.h>

namespace BECore::Tests {

    namespace {

        struct HeardEvent {
            PoolString name;
            float value = 0.0f;
            PoolString clip;
            PoolString node;
        };

        class EventLog : public SubscriptionHolder {
        public:
            EventLog() {
                Subscribe<AnimationEvents::ClipEvent, &EventLog::OnEvent>(this);
            }

            [[nodiscard]] size_t Count(PoolString name) const {
                size_t count = 0;
                for (const HeardEvent& heard : heard) {
                    count += heard.name == name ? 1 : 0;
                }
                return count;
            }

            Vector<HeardEvent> heard;
            /// Runs inside the event, so a case can stop the clip that is sending it
            MoveOnlyFunction<void()> then;

        private:
            void OnEvent(const AnimationEvents::ClipEvent& event) {
                heard.push_back({event.name, event.value, event.clip, event.node});
                if (then) {
                    then();
                }
            }
        };

    }  // namespace

    class ClipEventTest : public ClipMixFixture {
    protected:
        /// A one second ramp of the probe's speed with @p events
        static AnimationClip WithEvents(std::initializer_list<ClipEventKey> events) {
            AnimationClip clip = Speed(0.0f, 8.0f);
            clip.events = Vector<ClipEventKey>(events);
            return clip;
        }

        IntrusivePtr<TweenHandle> Play(const AnimationClip& clip, ClipBindReport* report = nullptr) {
            return PlayClip(_tweens, *_node, clip, {.name = "Pulse"}, report);
        }

        EventLog _log;
    };

    TEST_F(ClipEventTest, AnEventFiresOnceWhenTheTimePassesItAndCarriesItsPayload) {
        ClipBindReport report;
        const auto handle = Play(WithEvents({EventKey("Hit", 0.5f, 3.0f), EventKey("Late", 1.0f)}), &report);
        EXPECT_EQ(report.events, 2U);

        Frames(1);
        EXPECT_TRUE(_log.heard.empty());
        Frames(1);
        ASSERT_EQ(_log.heard.size(), 1U);
        EXPECT_EQ(_log.heard[0].name, "Hit"_intern);
        EXPECT_EQ(_log.heard[0].value, 3.0f);
        EXPECT_EQ(_log.heard[0].clip, "Pulse"_intern);
        EXPECT_EQ(_log.heard[0].node, "A"_intern);
        Frames(8);
        EXPECT_EQ(_log.Count("Hit"_intern), 1U);
        EXPECT_EQ(_log.Count("Late"_intern), 1U);
        EXPECT_TRUE(handle->IsFinished());
    }

    TEST_F(ClipEventTest, AClipPlayedWithNoNameSendsAnEmptyClipName) {
        const auto handle = PlayClip(_tweens, *_node, WithEvents({EventKey("Hit", 0.25f)}));
        Frames(1);
        ASSERT_EQ(_log.heard.size(), 1U);
        EXPECT_EQ(_log.heard[0].clip, PoolString());
    }

    TEST_F(ClipEventTest, ASeekIsALookAndOnlyTheEventsAfterItFireWhenPlayedOn) {
        const auto handle = Play(WithEvents({EventKey("A", 0.25f), EventKey("B", 0.5f), EventKey("C", 1.0f)}));
        ASSERT_TRUE(handle->Seek(0.5f));
        EXPECT_TRUE(_log.heard.empty());
        Frames(1);
        EXPECT_TRUE(_log.heard.empty());
        Frames(1);
        ASSERT_EQ(_log.heard.size(), 1U);
        EXPECT_EQ(_log.heard[0].name, "C"_intern);
    }

    TEST_F(ClipEventTest, AnEventFiresOncePerIterationOfARepeat) {
        AnimationClip clip = WithEvents({EventKey("Tick", 0.5f)});
        clip.repeat = 3;
        const auto handle = Play(clip);
        Frames(12);
        EXPECT_EQ(_log.Count("Tick"_intern), 3U);
        EXPECT_TRUE(handle->IsFinished());
    }

    TEST_F(ClipEventTest, TheBackwardLegOfAYoyoFiresAnEventAtTheMirroredTime) {
        AnimationClip clip = WithEvents({EventKey("Tick", 0.25f)});
        clip.repeat = 2;
        clip.yoyo = true;
        const auto handle = Play(clip);
        Frames(1);
        EXPECT_EQ(_log.heard.size(), 1U) << "forward, at 0.25";
        Frames(5);
        EXPECT_EQ(_log.heard.size(), 1U) << "1.5 seconds in: the backward leg is at 0.5 of its run";
        Frames(1);
        EXPECT_EQ(_log.heard.size(), 2U) << "1.75: the leg's 0.75, the mirror of 0.25";
        Frames(1);
        EXPECT_EQ(_log.heard.size(), 2U);
    }

    TEST_F(ClipEventTest, AnEventAtTimeZeroFiresAtTheFirstFrame) {
        const auto handle = Play(WithEvents({EventKey("Start", 0.0f)}));
        EXPECT_TRUE(_log.heard.empty());
        Frames(1);
        EXPECT_EQ(_log.Count("Start"_intern), 1U);
    }

    TEST_F(ClipEventTest, AnEventBeyondTheLastKeyLengthensTheClip) {
        const auto handle = Play(WithEvents({EventKey("End", 2.0f)}));
        Frames(4);
        EXPECT_FALSE(handle->IsFinished()) << "the ramp ended at 1, the event is at 2";
        Frames(3);
        EXPECT_TRUE(_log.heard.empty());
        Frames(1);
        EXPECT_EQ(_log.Count("End"_intern), 1U);
        EXPECT_TRUE(handle->IsFinished());
    }

    TEST_F(ClipEventTest, AClipOfOnlyEventsPlays) {
        AnimationClip clip;
        clip.events = {EventKey("Only", 0.5f)};
        const auto handle = Play(clip);
        Frames(2);
        EXPECT_EQ(_log.Count("Only"_intern), 1U);
        EXPECT_TRUE(handle->IsFinished());
    }

    TEST_F(ClipEventTest, ALayerAtWeightZeroIsSilentAndAudibleOnceItHasWeight) {
        const auto layer = Start(WithEvents({EventKey("Muted", 0.25f), EventKey("Heard", 0.75f)}), 0.0f);
        ASSERT_TRUE(layer);
        Frames(1);
        EXPECT_TRUE(_log.heard.empty()) << "the event passed while the weight was 0";
        ASSERT_TRUE(_mixer->SetWeight(*layer, 0.5f));
        Frames(2);
        ASSERT_EQ(_log.heard.size(), 1U);
        EXPECT_EQ(_log.heard[0].name, "Heard"_intern);
        EXPECT_EQ(_log.heard[0].node, "A"_intern);
    }

    TEST_F(ClipEventTest, AFadeToZeroSilencesTheEventsAfterIt) {
        const auto layer = Start(WithEvents({EventKey("Early", 0.25f), EventKey("Late", 0.75f)}), 1.0f);
        Frames(1);
        EXPECT_EQ(_log.Count("Early"_intern), 1U);
        ASSERT_TRUE(_mixer->SetWeight(*layer, 0.0f));
        Frames(3);
        EXPECT_EQ(_log.Count("Late"_intern), 0U);
    }

    TEST_F(ClipEventTest, ARemovedLayerNeverFires) {
        const auto layer = Start(WithEvents({EventKey("Never", 0.5f)}), 1.0f);
        _mixer->Remove(*layer);
        Frames(4);
        EXPECT_TRUE(_log.heard.empty());
    }

    TEST_F(ClipEventTest, ALayerSeekIsALookToo) {
        const auto layer = Start(WithEvents({EventKey("A", 0.25f), EventKey("B", 0.75f)}), 1.0f);
        ASSERT_TRUE(layer->GetHandle()->Seek(0.5f));
        EXPECT_TRUE(_log.heard.empty());
        Frames(2);
        ASSERT_EQ(_log.heard.size(), 1U);
        EXPECT_EQ(_log.heard[0].name, "B"_intern);
    }

    TEST_F(ClipEventTest, AHandlerThatRemovesItsLayerStopsTheClip) {
        const auto layer = Start(WithEvents({EventKey("Stop", 0.5f), EventKey("After", 0.75f)}), 1.0f);
        _log.then = [&] { _mixer->Remove(*layer); };
        Frames(2);
        EXPECT_EQ(_log.Count("Stop"_intern), 1U);
        const float stopped = Probe()._speed;
        Frames(4);
        EXPECT_EQ(_log.Count("After"_intern), 0U);
        EXPECT_EQ(Probe()._speed, stopped) << "nothing is written after the stop";
        EXPECT_FALSE(layer->IsAlive());
    }

    TEST_F(ClipEventTest, AHandlerThatResetsTheScopedTweenOfAPlainClipStopsIt) {
        ScopedTween tween(Play(WithEvents({EventKey("Stop", 0.5f), EventKey("After", 0.75f)})));
        _log.then = [&] { tween.Reset(); };
        Frames(2);
        EXPECT_EQ(_log.Count("Stop"_intern), 1U);
        const float stopped = Probe()._speed;
        Frames(4);
        EXPECT_EQ(_log.Count("After"_intern), 0U);
        EXPECT_EQ(Probe()._speed, stopped);
    }

    TEST_F(ClipEventTest, NoAllocationWhileAnEventFires) {
        const auto plain = Play(WithEvents({EventKey("Plain", 0.75f)}));
        const auto layer = Start(WithEvents({EventKey("Layer", 0.75f)}), 1.0f);
        _log.heard.reserve(8);
        Frames(2);  // the first frames of a play allocate once, with or without an event
        ExpectNoAllocations([&] { Frames(1); });
        EXPECT_EQ(_log.heard.size(), 2U);
    }

}  // namespace BECore::Tests
