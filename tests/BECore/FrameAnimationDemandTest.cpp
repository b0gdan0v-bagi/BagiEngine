#include <BECore/Animation/ScopedTween.h>
#include <BECore/Animation/Timeline.h>
#include <BECore/Animation/TweenManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/ControlTestSupport.h>
#include <Common/FrameLoopHarness.h>

namespace BECore::Tests {

    namespace {

        constexpr double kLongSeconds = 10.0;
        constexpr double kIdleSeconds = 2.0;
        constexpr int kMaxFrames = 1000;
        constexpr float kStep = 0.25f;
        constexpr float kShortSeconds = 0.5f;  // of the tween and of the particles of "Burst"
        // A turn so long that a test never reaches its end: the value of the loop is the seconds it has moved
        constexpr float kTurnSeconds = 100.0f;
        constexpr int kShortFrames = static_cast<int>(kShortSeconds / FrameLoopHarness::kFrameSeconds);
        constexpr int kFullRate = static_cast<int>(1.0 / FrameLoopHarness::kFrameSeconds);
        constexpr int kDecorativeRate = static_cast<int>(FramePacingParams::kDefaultDecorativeFps);
        constexpr int kRateSlack = 2;

        // "Burst" is a finite effect that waits to be burst, "Glow" an endless decorative one and "Rain" an endless one at the full rate; none plays on its own
        constexpr StringView kEffectScenes = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Effects"><nodes>
    <node name="Burst"><components>
      <component type="TransformComponent" x="0" y="0"/>
      <component type="RectComponent" width="0" height="0"/>
      <component type="ParticleEmitterComponent" playOnStart="false"><effect burstCount="4" lifetimeMin="0.5" lifetimeMax="0.5"/></component>
    </components></node>
    <node name="Glow"><components>
      <component type="TransformComponent" x="0" y="0"/>
      <component type="RectComponent" width="0" height="0"/>
      <component type="ParticleEmitterComponent" playOnStart="false"><effect looping="true" rate="32" maxParticles="64" lifetimeMin="1" lifetimeMax="1" frameClass="DecorativeLoop"/></component>
    </components></node>
    <node name="Rain"><components>
      <component type="TransformComponent" x="0" y="0"/>
      <component type="RectComponent" width="0" height="0"/>
      <component type="ParticleEmitterComponent" playOnStart="false"><effect looping="true" rate="32" maxParticles="64" lifetimeMin="1" lifetimeMax="1"/></component>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Empty"><nodes/></scene>
</scenes></SceneManager>)";

        FramePacingParams IdleSoon() {
            return {.mode = FramePacingMode::OnDemand, .idleSeconds = kIdleSeconds};
        }

        /// What a demand of its own is asked for once the frames it still owes ran
        FramePlanKind Asked(FrameDemand& demand) {
            const FrameDemand::Clock::time_point now{std::chrono::hours(1)};
            for (int i = 0; i <= FrameDemand::kSettleFrames; ++i) {
                demand.BeginFrame(now);
                demand.EndFrame();
            }
            return demand.Plan(now, {}).kind;
        }

        IntrusivePtr<ParticleEmitterComponent> Emitter(PoolString name) {
            Scene* scene = CoreManager::GetSceneManager().GetSceneByName("Effects"_intern);
            for (const auto& node : scene->GetRootNode().GetChildren()) {
                if (node->GetName() == name) {
                    return node->GetComponent<ParticleEmitterComponent>();
                }
            }
            return {};
        }

        /// Frames in a row while @p emitter has live particles
        int FramesUntilTheLastDied(FrameLoopHarness& loop, const ParticleEmitterComponent& emitter) {
            int frames = 0;
            while (frames < kMaxFrames && (frames == 0 || emitter.GetLiveCount() > 0)) {
                if (loop.Step() != FramePlanKind::Frame) {
                    break;
                }
                ++frames;
            }
            return frames;
        }

        /// Input that ends a sleep: the frame it wakes has no time to measure yet, the one after it has
        void GiveInput(FrameLoopHarness& loop) {
            CoreManager::GetFrameDemand().NoteInput(loop.Now());
            WakeMainLoop();
            ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
            ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
        }

        /// Reads the root element of @p xml into @p out, as whatever carries the type in data does. Use through ASSERT_NO_FATAL_FAILURE
        template <typename T>
        void ReadData(StringView xml, T& out) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml)) << xml.data();
            out.Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors()) << xml.data();
        }

        ScopedTween Spin(float& seconds) {
            return ScopedTween(CoreManager::GetTweens().Loop<float>(0.0f, kTurnSeconds, {.duration = kTurnSeconds}, [&seconds](const float& value) { seconds = value; }));
        }

        /// Tweens and particles ask the loop for frames by their rate class (`BECore/Time/CLAUDE.md`)
        class FrameAnimationDemandTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void TearDown() override {
                CoreManager::GetControlService().SetManualClock(false);
            }
        };

    }  // namespace

    TEST_F(FrameAnimationDemandTest, ATweenHoldsATokenOfItsClassUntilItEnds) {
        FrameDemand demand;
        demand.Configure({.mode = FramePacingMode::OnDemand});
        TweenManager tweens(demand);
        const auto ignore = [](const float&) {};
        ASSERT_EQ(Asked(demand), FramePlanKind::Sleep);

        tweens.Delay(kStep);
        EXPECT_EQ(Asked(demand), FramePlanKind::Frame);
        tweens.Advance(kStep);
        EXPECT_EQ(Asked(demand), FramePlanKind::Sleep) << "completed";

        const auto loop = tweens.Loop<float>(0.0f, 1.0f, {.duration = 1.0f}, ignore);
        EXPECT_EQ(Asked(demand), FramePlanKind::Paced) << "a loop only decorates";
        const auto delay = tweens.Delay(kStep);
        EXPECT_EQ(Asked(demand), FramePlanKind::Frame);
        delay->Cancel();
        EXPECT_EQ(Asked(demand), FramePlanKind::Paced);
        loop->Cancel();
        EXPECT_EQ(Asked(demand), FramePlanKind::Sleep) << "cancelled";

        tweens.Start<float>(0.0f, 1.0f, {.duration = 1.0f, .frameClass = AnimationFrameClass::DecorativeLoop}, ignore);
        EXPECT_EQ(Asked(demand), FramePlanKind::Paced) << "the class a start names";
        tweens.Loop<float>(0.0f, 1.0f, {.duration = 1.0f, .frameClass = AnimationFrameClass::Interactive}, ignore);
        EXPECT_EQ(Asked(demand), FramePlanKind::Frame) << "the class a loop names";
        EXPECT_EQ(tweens.GetActiveCount(AnimationFrameClass::Interactive), 1u);
        tweens.CancelAll();
        EXPECT_EQ(Asked(demand), FramePlanKind::Sleep);

        {
            TweenManager shortLived(demand);
            shortLived.Delay(kStep);
            EXPECT_EQ(Asked(demand), FramePlanKind::Frame);
        }
        EXPECT_EQ(Asked(demand), FramePlanKind::Sleep) << "the manager gave its tokens back";
    }

    TEST_F(FrameAnimationDemandTest, TheFrameClassOfATweenAndOfATimelineIsReadFromData) {
        FrameDemand demand;
        demand.Configure({.mode = FramePacingMode::OnDemand});
        TweenManager tweens(demand);

        TweenSettings settings;
        ASSERT_NO_FATAL_FAILURE(ReadData(R"(<tween duration="2" frameClass="Interactive"/>)", settings));
        EXPECT_FLOAT_EQ(settings.duration, 2.0f);
        const auto loop = tweens.Loop<float>(0.0f, 1.0f, settings, [](const float&) {});
        EXPECT_EQ(loop->GetFrameClass(), AnimationFrameClass::Interactive);
        EXPECT_EQ(Asked(demand), FramePlanKind::Frame) << "a loop is paced unless its data says otherwise";
        loop->Cancel();

        Timeline timeline;
        ASSERT_NO_FATAL_FAILURE(ReadData(R"(<timeline frameClass="DecorativeLoop"/>)", timeline));
        timeline.AppendDelay(kShortSeconds);
        const auto play = tweens.Play(std::move(timeline));
        EXPECT_EQ(play->GetFrameClass(), AnimationFrameClass::DecorativeLoop);
        EXPECT_EQ(Asked(demand), FramePlanKind::Paced) << "a finite timeline runs at the full rate unless its data says otherwise";
    }

    TEST_F(FrameAnimationDemandTest, TweensThatStartAndEndInsideAWalkKeepTheTokensExact) {
        FrameDemand demand;
        demand.Configure({.mode = FramePacingMode::OnDemand});
        TweenManager tweens(demand);
        tweens.Delay(kStep, [&tweens] { tweens.Loop<float>(0.0f, 1.0f, {.duration = 1.0f}, [](const float&) {}); });
        tweens.Advance(kStep);
        EXPECT_EQ(Asked(demand), FramePlanKind::Paced) << "the link of a chain waits for the next walk and is counted";

        IntrusivePtr<TweenHandle> self;
        self = tweens.Start<float>(0.0f, 1.0f, {.duration = 1.0f}, [&self](const float&) { self->Cancel(); });
        tweens.Advance(kStep);
        EXPECT_EQ(Asked(demand), FramePlanKind::Paced) << "a setter cancelled its own tween";

        tweens.Delay(kStep, [&tweens] {
            tweens.Clear();
            tweens.Delay(kStep);
        });
        tweens.Advance(kStep);
        EXPECT_EQ(Asked(demand), FramePlanKind::Frame) << "started after the Clear of the same walk";
        EXPECT_EQ(tweens.GetActiveCount(), 1u);
        tweens.Advance(kStep);
        EXPECT_EQ(Asked(demand), FramePlanKind::Sleep);

        tweens.SetTimeStopped(true);
        tweens.Delay(kStep);
        EXPECT_EQ(Asked(demand), FramePlanKind::Sleep) << "nothing advances it";
        tweens.SetTimeStopped(false);
        EXPECT_EQ(Asked(demand), FramePlanKind::Frame);
    }

    TEST_F(FrameAnimationDemandTest, ARunningTweenKeepsFramesUntilItEnds) {
        FrameLoopHarness loop;
        ASSERT_TRUE(loop.Settle());
        float value = 0.0f;
        const auto tween = CoreManager::GetTweens().Start<float>(0.0f, 1.0f, {.duration = kShortSeconds}, [&value](const float& x) { value = x; });

        int frames = 0;
        while (!tween->IsFinished() && frames < kMaxFrames) {
            ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
            ++frames;
        }

        EXPECT_EQ(value, 1.0f);
        EXPECT_NEAR(frames, kShortFrames, kRateSlack);
        ASSERT_TRUE(loop.Settle());
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
    }

    TEST_F(FrameAnimationDemandTest, ADecorativeLoopIsPacedAndStandsStillWithoutInputOrInLowPower) {
        FrameLoopHarness loop(FrameLoopHarness::kEmptyScene, IdleSoon());
        ASSERT_TRUE(loop.Settle());
        FrameDemand& demand = CoreManager::GetFrameDemand();
        float seconds = 0.0f;
        const ScopedTween spin = Spin(seconds);
        demand.NoteInput(loop.Now());

        const int frames = loop.Run(1.0);
        EXPECT_LE(frames, kDecorativeRate + kRateSlack);
        EXPECT_GE(frames, kDecorativeRate - kRateSlack);
        EXPECT_NEAR(seconds, 1.0f, 0.1f) << "a paced wait is time like any other";

        loop.Run(kIdleSeconds);
        ASSERT_TRUE(loop.Settle());
        float held = seconds;
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        demand.Request();
        ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
        EXPECT_EQ(seconds, held) << "a frame that runs for another reason leaves it";

        ASSERT_TRUE(loop.Settle());
        ASSERT_NO_FATAL_FAILURE(GiveInput(loop));
        EXPECT_GT(seconds, held);
        EXPECT_LE(seconds, held + 2.0f * static_cast<float>(FrameLoopHarness::kFrameSeconds)) << "it goes on from where it stood";

        FramePacingParams params = demand.GetParams();
        params.lowPower = true;
        demand.Configure(params);
        demand.Request();
        ASSERT_TRUE(loop.Settle());
        held = seconds;
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        EXPECT_EQ(seconds, held);
        params.lowPower = false;
        demand.Configure(params);
        demand.Request();
        demand.NoteInput(loop.Now());
        loop.Run(1.0);
        EXPECT_GT(seconds, held);
    }

    TEST_F(FrameAnimationDemandTest, APausedGameSleepsOverItsTweens) {
        FrameLoopHarness loop;
        ASSERT_TRUE(loop.Settle());
        CoreManager::GetPause().SetPaused(true);
        const auto tween = CoreManager::GetTweens().Delay(kShortSeconds);

        ASSERT_TRUE(loop.Settle());
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        EXPECT_FALSE(tween->IsFinished());

        CoreManager::GetPause().SetPaused(false);
        loop.Run(1.0);
        EXPECT_TRUE(tween->IsFinished());
    }

    TEST_F(FrameAnimationDemandTest, AStepOfTheManualClockMovesWhatTheIdleTimeHeld) {
        FrameLoopHarness loop(FrameLoopHarness::kEmptyScene, IdleSoon());
        float seconds = 0.0f;
        const ScopedTween spin = Spin(seconds);
        loop.Run(kLongSeconds);
        ASSERT_TRUE(CoreManager::GetFrameDemand().IsDecorativeHeld());
        const float held = seconds;

        ControlService& control = CoreManager::GetControlService();
        control.SetManualClock(true);
        CoreManager::GetPause().SetPaused(true);
        int replies = 0;
        control.Post(MakeRequestText(1, "step", R"({"frames":5,"dt":0.1})"), [&replies](String) { ++replies; });
        control.Drain();  // by the idle cycle of the manual clock, which is no frame
        for (int i = 0; i < kMaxFrames && replies == 0; ++i) {
            loop.Step();
        }

        ASSERT_EQ(replies, 1);
        EXPECT_NEAR(seconds, held + 0.5f, 1e-4f);
    }

    TEST_F(FrameAnimationDemandTest, ABurstKeepsFramesUntilItsLastParticleDied) {
        FrameLoopHarness loop(kEffectScenes);
        ASSERT_TRUE(loop.Settle());
        const auto emitter = Emitter("Burst"_intern);
        ASSERT_TRUE(emitter);

        emitter->Burst(0.0f, 0.0f);

        EXPECT_NEAR(FramesUntilTheLastDied(loop, *emitter), kShortFrames, kRateSlack);
        EXPECT_EQ(emitter->GetLiveCount(), 0u);
        ASSERT_TRUE(loop.Settle());
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
    }

    TEST_F(FrameAnimationDemandTest, ABurstFiredAfterTheUpdateOfItsEmitterIsPlayedOut) {
        FrameLoopHarness loop(kEffectScenes);
        ASSERT_TRUE(loop.Settle());
        const auto emitter = Emitter("Burst"_intern);
        ASSERT_TRUE(emitter);
        CoreManager::GetFrameDemand().Request();
        for (int i = 0; i < FrameDemand::kSettleFrames; ++i) {
            ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
        }

        // The last frame anything owes: only the burst itself can ask for the next one
        loop.RunAfterNextUpdate([&emitter] { emitter->Burst(0.0f, 0.0f); });
        ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
        ASSERT_GT(emitter->GetLiveCount(), 0u);

        EXPECT_GE(FramesUntilTheLastDied(loop, *emitter), kShortFrames - kRateSlack);
        EXPECT_EQ(emitter->GetLiveCount(), 0u);
    }

    TEST_F(FrameAnimationDemandTest, ADecorativeEmitterIsPacedAndKeepsItsPictureWithoutInput) {
        FrameLoopHarness loop(kEffectScenes, IdleSoon());
        ASSERT_TRUE(loop.Settle());
        FrameDemand& demand = CoreManager::GetFrameDemand();
        const auto emitter = Emitter("Glow"_intern);
        ASSERT_TRUE(emitter);
        demand.NoteInput(loop.Now());
        emitter->Play();
        loop.Run(0.5);

        const int frames = loop.Run(1.0);
        EXPECT_LE(frames, kDecorativeRate + kRateSlack);
        EXPECT_GE(frames, kDecorativeRate - kRateSlack);

        loop.Run(kIdleSeconds);
        ASSERT_TRUE(loop.Settle());
        const double time = emitter->GetSimulation().GetTime();
        const size_t live = emitter->GetLiveCount();
        ASSERT_GT(live, 0u);
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        demand.Request();
        ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
        EXPECT_EQ(emitter->GetSimulation().GetTime(), time);
        EXPECT_EQ(emitter->GetLiveCount(), live);

        ASSERT_TRUE(loop.Settle());
        ASSERT_NO_FATAL_FAILURE(GiveInput(loop));
        EXPECT_GT(emitter->GetSimulation().GetTime(), time);
        EXPECT_LE(emitter->GetSimulation().GetTime(), time + 2.0 * FrameLoopHarness::kFrameSeconds);
    }

    TEST_F(FrameAnimationDemandTest, AnEmitterOfASceneMadeInactiveLetsTheLoopSleep) {
        FrameLoopHarness loop(kEffectScenes);
        ASSERT_TRUE(loop.Settle());
        const auto emitter = Emitter("Rain"_intern);
        ASSERT_TRUE(emitter);
        emitter->Play();
        EXPECT_GE(loop.Run(1.0), kFullRate - kRateSlack);

        loop.RunAfterNextUpdate([] { CoreManager::GetSceneManager().SetActiveScene("Empty"_intern); });
        ASSERT_EQ(loop.Step(), FramePlanKind::Frame);

        ASSERT_TRUE(loop.Settle());
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        EXPECT_TRUE(emitter->NeedsFrames()) << "it still plays, in a scene nobody updates";
    }

    TEST_F(FrameAnimationDemandTest, AnEmitterThatIsEnabledAgainAsksForAFrame) {
        FrameLoopHarness loop(kEffectScenes);
        ASSERT_TRUE(loop.Settle());
        const auto emitter = Emitter("Burst"_intern);
        ASSERT_TRUE(emitter);
        emitter->Burst(0.0f, 0.0f);
        ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
        emitter->SetEnabled(false);
        ASSERT_TRUE(loop.Settle());
        EXPECT_EQ(loop.Run(kLongSeconds), 0) << "a disabled emitter is frozen";

        emitter->SetEnabled(true);

        EXPECT_GT(FramesUntilTheLastDied(loop, *emitter), FrameDemand::kSettleFrames + 1) << "it goes on until its particles died";
        EXPECT_EQ(emitter->GetLiveCount(), 0u);
    }

}  // namespace BECore::Tests
