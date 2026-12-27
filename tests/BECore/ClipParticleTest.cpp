// The `Particle` sub-track of an AnimationClip (BECore/Clips/ClipBinder): an emitter plays on a stretch of the clip's time line, through PlayClip,
// through a layer of a ClipMixer and inside a nested clip, and stops however the clip ends.

#include <BECore/Animation/ScopedTween.h>
#include <BECore/ClipMixFixture.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/AnimationPlayerComponent.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Spatial/ParticleEmitter3DComponent.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    class ClipParticleTest : public ClipMixFixture {
    protected:
        void SetUp() override {
            ClipMixFixture::SetUp();
            _folder = TestTempDirectory("clip_particle");
            MakeEmptyDirectory(_folder);
            _sparks = AddEmitter(*_node, "Sparks");
        }

        void TearDown() override {
            CoreManager::GetTweens().Clear();
            _configs.reset();
            RemoveDirectory(_folder);
            ClipMixFixture::TearDown();
        }

        /// A looping emitter that is not playing, on a new child @p name of @p parent, so that `IsEmitting()` is what the clip decided
        IntrusivePtr<ParticleEmitterComponent> AddEmitter(SceneNode& parent, StringView name) {
            IntrusivePtr<SceneNode> child = Require(_manager->GetSceneByName("Main"_intern)).CreateNode(PoolString::Intern(name), &parent);
            return AddEmitterTo(*child);
        }

        static IntrusivePtr<ParticleEmitterComponent> AddEmitterTo(SceneNode& node) {
            IntrusivePtr<ParticleEmitterComponent> emitter = New<ParticleEmitterComponent>();
            emitter->_playOnStart = false;
            emitter->_effect.looping = true;
            emitter->_effect.rate = 32.0f;
            emitter->_effect.maxParticles = 64;
            node.AddComponent(emitter);
            return emitter;
        }

        /// A clip of two seconds with @p subTrack in it: the probe's speed ramps over 2 s, so the clip does not end before the stretch does
        static AnimationClip ClipWith(const ClipSubTrack& subTrack) {
            AnimationClip clip = Speed(0.0f, 8.0f, 2.0f);
            clip.subTracks = {subTrack};
            return clip;
        }

        /// The stretch 0.5 to 1.5 of the child "Sparks"
        static AnimationClip Standard() {
            return ClipWith(ParticleSubTrack("child/Sparks", 0.5f, 1.0f));
        }

        /// The stretch 0.5 to 2.0, to the end of the clip
        static AnimationClip Long() {
            return ClipWith(ParticleSubTrack("child/Sparks", 0.5f, 1.5f));
        }

        IntrusivePtr<TweenHandle> Play(const AnimationClip& clip, ClipBindReport* report = nullptr) {
            return PlayClip(_tweens, *_node, clip, {.name = "Pulse", .configs = _configs.get()}, report);
        }

        void Provide(const Vector<Pair<String, String>>& clips) {
            for (const auto& [name, text] : clips) {
                WriteFile(_folder / Format("{}.xml", name), text);
            }
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _folder));
            _configs = MakeUnique<ConfigManager>(_fileSystem);
            _configs->Initialize();
        }

        /// @p count frames in which the scene updates after the tweens, as in the app, so that the emitters step
        void Steps(int count) {
            for (int frame = 0; frame < count; ++frame) {
                Frames(1);
                CoreManager::GetTime().Advance(kFrame);
                _manager->UpdateAll();
            }
        }

        /// A one-shot of @p count particles that outlive the test
        static void MakeOneShot(ParticleEmitterComponent& emitter, int32_t count) {
            emitter._effect.looping = false;
            emitter._effect.burstCount = count;
            emitter._effect.lifetimeMin = 100.0f;
            emitter._effect.lifetimeMax = 100.0f;
        }

        /// Whether the emitter is emitting after each of @p count frames, as text of `1` and `.`
        String Emitting(int count, const IntrusivePtr<ParticleEmitterComponent>& emitter) {
            String seen;
            for (int frame = 0; frame < count; ++frame) {
                Frames(1);
                seen += emitter->IsEmitting() ? '1' : '.';
            }
            return seen;
        }

        Path _folder;
        FileSystem _fileSystem;
        UniquePtr<ConfigManager> _configs;
        IntrusivePtr<ParticleEmitterComponent> _sparks;
    };

    TEST_F(ClipParticleTest, TheEmitterPlaysInsideTheStretchAndNotBeforeOrAfter) {
        ClipBindReport report;
        const auto handle = Play(Standard(), &report);
        EXPECT_EQ(report.particles, 1U);
        EXPECT_EQ(report.subSkipped, 0U);
        EXPECT_FALSE(_sparks->IsEmitting());
        // Frames end at 0.25 ... 2.0; the stretch is open between 0.5 and 1.5, both exclusive
        EXPECT_EQ(Emitting(8, _sparks), "..111...");
        EXPECT_TRUE(handle->IsFinished());
    }

    TEST_F(ClipParticleTest, AnEmitterOfA3DNodePlaysInsideTheStretch) {
        IntrusivePtr<SceneNode> node = Require(_manager->GetSceneByName("Main"_intern)).CreateNode("Smoke"_intern, _node.Get());
        node->AddComponent(New<TransformComponent>());
        const IntrusivePtr<ParticleEmitter3DComponent> smoke = New<ParticleEmitter3DComponent>();
        smoke->_playOnStart = false;
        smoke->_effect.looping = true;
        node->AddComponent(smoke);
        ClipBindReport report;
        const auto handle = Play(ClipWith(ParticleSubTrack("child/Smoke", 0.5f, 1.0f)), &report);
        EXPECT_EQ(report.particles, 1U);
        String seen;
        for (int frame = 0; frame < 8; ++frame) {
            Frames(1);
            seen += smoke->IsEmitting() ? '1' : '.';
        }
        EXPECT_EQ(seen, "..111...");
    }

    TEST_F(ClipParticleTest, ATargetThatIsEmptyIsTheRootAndAPathGoesDownTheChildren) {
        const IntrusivePtr<ParticleEmitterComponent> onRoot = AddEmitterTo(*_node);
        const IntrusivePtr<ParticleEmitterComponent> deep = AddEmitter(_sparks->GetNode(), "Deep");
        AnimationClip clip = ClipWith(ParticleSubTrack("", 0.5f, 0.5f));
        clip.subTracks.push_back(ParticleSubTrack("child/Sparks/child/Deep", 1.0f, 0.5f));
        ClipBindReport report;
        const auto handle = Play(clip, &report);
        EXPECT_EQ(report.particles, 2U);
        Frames(3);
        EXPECT_TRUE(onRoot->IsEmitting());
        EXPECT_FALSE(deep->IsEmitting());
        Frames(1);
        EXPECT_FALSE(onRoot->IsEmitting());
        Frames(1);
        EXPECT_TRUE(deep->IsEmitting());
    }

    TEST_F(ClipParticleTest, AnEmitterPlaysAndLivesWhileTheStretchIsOpenThroughTheSceneUpdate) {
        const auto handle = Play(Standard());
        Frames(3);
        ASSERT_TRUE(_sparks->IsEmitting());
        for (int frame = 0; frame < 4; ++frame) {
            CoreManager::GetTime().Advance(0.25);
            _manager->UpdateAll();
        }
        EXPECT_GT(_sparks->GetLiveCount(), 0U);
    }

    TEST_F(ClipParticleTest, ARepeatPlaysTheStretchOncePerIteration) {
        AnimationClip clip = Standard();
        clip.repeat = 2;
        const auto handle = Play(clip);
        const String iteration = "..111...";
        EXPECT_EQ(Emitting(16, _sparks), iteration + iteration);
    }

    TEST_F(ClipParticleTest, TheBackwardLegOfAYoyoPlaysTheStretchAgainMirrored) {
        AnimationClip clip = ClipWith(ParticleSubTrack("child/Sparks", 0.25f, 0.5f));
        clip.repeat = 2;
        clip.yoyo = true;
        const auto handle = Play(clip);
        // Forward 0.25 to 0.75, then the leg runs from 2 to 4 and the stretch is at 2 + (2 - 0.75) to 2 + (2 - 0.25)
        EXPECT_EQ(Emitting(16, _sparks), ".1" + String(11, '.') + "1..");
    }

    TEST_F(ClipParticleTest, ASeekIntoTheStretchStartsTheEmitterAndOneToOrPastItsEndStopsIt) {
        const auto handle = Play(Standard());
        ASSERT_TRUE(handle->Seek(1.0f));
        EXPECT_TRUE(_sparks->IsEmitting());
        ASSERT_TRUE(handle->Seek(1.5f));
        EXPECT_FALSE(_sparks->IsEmitting());
        ASSERT_TRUE(handle->Seek(0.75f));
        EXPECT_TRUE(_sparks->IsEmitting());
        ASSERT_TRUE(handle->Seek(0.0f));
        EXPECT_FALSE(_sparks->IsEmitting());
    }

    TEST_F(ClipParticleTest, ALayerAtWeightZeroStartsNothingAndAWeightAboveZeroStartsItAgain) {
        const auto layer = Start(Long(), 0.0f);
        ASSERT_TRUE(layer);
        EXPECT_EQ(Emitting(4, _sparks), "....");
        ASSERT_TRUE(_mixer->SetWeight(*layer, 1.0f));
        EXPECT_EQ(Emitting(1, _sparks), "1");
        ASSERT_TRUE(_mixer->SetWeight(*layer, 0.0f));
        EXPECT_EQ(Emitting(1, _sparks), ".") << "a muted layer stops the emission";
        ASSERT_TRUE(_mixer->SetWeight(*layer, 0.5f));
        EXPECT_EQ(Emitting(1, _sparks), "1");
    }

    TEST_F(ClipParticleTest, AFadeOfTheWeightToZeroInsideTheStretchStopsTheEmitter) {
        const auto layer = Start(Long(), 1.0f);
        ASSERT_TRUE(layer);
        EXPECT_EQ(Emitting(3, _sparks), "..1");
        ASSERT_TRUE(_mixer->Fade(_tweens, *layer, 0.0f, 0.5f));
        Frames(3);
        EXPECT_FALSE(_sparks->IsEmitting());
    }

    TEST_F(ClipParticleTest, ThePlainClipIsAlwaysAudible) {
        const auto handle = Play(Standard());
        EXPECT_EQ(Emitting(3, _sparks), "..1");
    }

    TEST_F(ClipParticleTest, TheEmitterStopsWhenTheClipIsCancelledInsideTheStretch) {
        {
            ScopedTween scoped(Play(Standard()));
            Frames(3);
            EXPECT_TRUE(_sparks->IsEmitting());
        }
        EXPECT_FALSE(_sparks->IsEmitting());
        {
            const auto handle = Play(Standard());
            Frames(3);
            EXPECT_TRUE(_sparks->IsEmitting());
            handle->Cancel();
        }
        EXPECT_FALSE(_sparks->IsEmitting());
    }

    TEST_F(ClipParticleTest, TheEmitterStopsWhenItsLayerIsRemovedOrTheMixerIsCleared) {
        const auto layer = Start(Standard(), 1.0f);
        Frames(3);
        ASSERT_TRUE(_sparks->IsEmitting());
        _mixer->Remove(*layer);
        EXPECT_FALSE(_sparks->IsEmitting());

        const auto second = Start(Standard(), 1.0f);
        Frames(3);
        ASSERT_TRUE(_sparks->IsEmitting());
        _mixer->Clear();
        EXPECT_FALSE(_sparks->IsEmitting());
    }

    TEST_F(ClipParticleTest, TheEmitterStopsWhenTheNodeThatHoldsTheClipIsRemoved) {
        IntrusivePtr<SceneNode> holder = Require(_manager->GetSceneByName("Main"_intern)).CreateNode("Holder"_intern, _root.Get());
        const IntrusivePtr<ParticleEmitterComponent> emitter = AddEmitter(*holder, "Fire");
        const IntrusivePtr<AnimationPlayerComponent> player = New<AnimationPlayerComponent>();
        player->_playOnStart = false;
        player->_clip = ClipWith(ParticleSubTrack("child/Fire", 0.5f, 1.0f));
        holder->AddComponent(player);
        ASSERT_TRUE(player->Play());
        for (int frame = 0; frame < 3; ++frame) {
            CoreManager::GetTweens().Advance(kFrame);
        }
        ASSERT_TRUE(emitter->IsEmitting());
        _root->RemoveChild(holder.Get());
        EXPECT_FALSE(emitter->IsEmitting());
    }

    TEST_F(ClipParticleTest, TheComponentStopStopsTheEmitter) {
        const IntrusivePtr<AnimationPlayerComponent> player = New<AnimationPlayerComponent>();
        player->_playOnStart = false;
        player->_clip = Standard();
        _node->AddComponent(player);
        ASSERT_TRUE(player->Play());
        for (int frame = 0; frame < 3; ++frame) {
            CoreManager::GetTweens().Advance(kFrame);
        }
        ASSERT_TRUE(_sparks->IsEmitting());
        player->Stop();
        EXPECT_FALSE(_sparks->IsEmitting());
    }

    TEST_F(ClipParticleTest, ANestedClipsStretchTakesTimeOverItsSpeed) {
        // The nested clip's stretch is 1 to 2 of its own seconds: at speed 2 it is 0.5 to 1 of the parent's, opened after the start 0
        Provide({{"Nested", R"(<Clip><subTracks><subTrack kind="Particle" target="child/Sparks" start="1" length="1"/></subTracks></Clip>)"}});
        AnimationClip parent = Speed(0.0f, 8.0f, 2.0f);
        parent.subTracks = {SubTrack("Nested", 0.0f, 2.0f)};
        ClipBindReport report;
        const auto handle = Play(parent, &report);
        EXPECT_EQ(report.particles, 1U);
        EXPECT_EQ(Emitting(4, _sparks), "..1.");
    }

    TEST_F(ClipParticleTest, ATargetThatDoesNotResolveIsOneErrorAndTheRestPlays) {
        AnimationClip clip = Standard();
        clip.subTracks.push_back(ParticleSubTrack("child/Ghost", 0.0f, 1.0f));
        const IntrusivePtr<SceneNode> bare = Require(_manager->GetSceneByName("Main"_intern)).CreateNode("Bare"_intern, _node.Get());
        clip.subTracks.push_back(ParticleSubTrack("child/Bare", 0.0f, 1.0f));
        const LogRecorder log;
        ClipBindReport report;
        const auto handle = Play(clip, &report);
        LogEvent::Flush();
        EXPECT_EQ(report.particles, 1U);
        EXPECT_EQ(report.subSkipped, 2U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Pulse': sub-track 1 ('child/Ghost'): there is no child 'Ghost'"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Pulse': sub-track 2 ('child/Bare'): the node has no ParticleEmitterComponent or ParticleEmitter3DComponent"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Pulse'"}), 2U);
        EXPECT_EQ(Emitting(3, _sparks), "..1");
    }

    TEST_F(ClipParticleTest, AMalformedTargetIsASkippedSubTrack) {
        const LogRecorder log;
        for (const char* target : {"Sparks", "child/", "child//child/Sparks", "child/Sparks/"}) {
            ClipBindReport report;
            const auto handle = Play(ClipWith(ParticleSubTrack(target, 0.5f, 1.0f)), &report);
            EXPECT_EQ(report.particles, 0U) << target;
            EXPECT_EQ(report.subSkipped, 1U) << target;
        }
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Pulse': sub-track 0"}), 4U);
    }

    TEST_F(ClipParticleTest, CheckClipReportsAnUnresolvedTargetAsASubTrackFault) {
        AnimationClip clip = Standard();
        clip.subTracks.push_back(ParticleSubTrack("child/Ghost", 0.0f, 1.0f));
        clip.subTracks.push_back(ParticleSubTrack("child/Sparks", 0.0f, 1.0f));
        const Vector<ClipTrackFault> faults = CheckClip(*_node, clip, _configs.get());
        ASSERT_EQ(faults.size(), 1U);
        EXPECT_EQ(faults[0].track, ClipTrackFault::kNone);
        EXPECT_EQ(faults[0].subTrack, 1U);
        EXPECT_EQ(faults[0].path, "child/Ghost");
        EXPECT_EQ(faults[0].reason, "there is no child 'Ghost'");
        EXPECT_FALSE(_sparks->IsEmitting()) << "a check plays nothing";
    }

    TEST_F(ClipParticleTest, ACheckedNestedClipsTargetIsFaultedAtItsOwnSubTrack) {
        Provide({{"Nested", R"(<Clip><subTracks><subTrack kind="Particle" target="child/Ghost" length="1"/></subTracks></Clip>)"}});
        AnimationClip parent;
        parent.subTracks = {SubTrack("Nested")};
        const Vector<ClipTrackFault> faults = CheckClip(*_node, parent, _configs.get());
        ASSERT_EQ(faults.size(), 1U);
        EXPECT_EQ(faults[0].clip, "Nested");
        EXPECT_EQ(faults[0].subTrack, 0U);
        EXPECT_EQ(faults[0].path, "child/Ghost");
    }

    TEST_F(ClipParticleTest, AStretchThatAStepJumpsOverFiresAOneShotBurstOnce) {
        MakeOneShot(*_sparks, 4);
        const auto handle = Play(ClipWith(ParticleSubTrack("child/Sparks", 0.5f, 0.01f)));
        Steps(8);
        EXPECT_EQ(_sparks->GetLiveCount(), 4U);
        EXPECT_FALSE(_sparks->IsEmitting());
    }

    TEST_F(ClipParticleTest, AJumpedStretchThatEndsTheClipStillFires) {
        MakeOneShot(*_sparks, 4);
        AnimationClip clip;
        clip.subTracks = {ParticleSubTrack("child/Sparks", 0.5f, 0.01f)};
        const auto handle = Play(clip);
        Steps(3);
        EXPECT_TRUE(handle->IsFinished());
        EXPECT_EQ(_sparks->GetLiveCount(), 4U);
    }

    TEST_F(ClipParticleTest, ALoopingEmitterPlaysAJumpedStretchForOneUpdate) {
        // A lifetime that outlives the test, so that the count is what was spawned
        _sparks->_effect.lifetimeMin = 100.0f;
        _sparks->_effect.lifetimeMax = 100.0f;
        const auto handle = Play(ClipWith(ParticleSubTrack("child/Sparks", 0.5f, 0.01f)));
        Steps(8);
        // Rate 32 for one update of 0.25 s
        EXPECT_EQ(_sparks->GetLiveCount(), 8U);
        EXPECT_FALSE(_sparks->IsEmitting());
    }

    TEST_F(ClipParticleTest, BothLegsOfAYoyoFireAJumpedStretch) {
        MakeOneShot(*_sparks, 4);
        AnimationClip clip = ClipWith(ParticleSubTrack("child/Sparks", 0.6f, 0.05f));
        clip.repeat = 2;
        clip.yoyo = true;
        const auto handle = Play(clip);
        Steps(8);
        EXPECT_EQ(_sparks->GetLiveCount(), 4U);
        Steps(8);
        EXPECT_EQ(_sparks->GetLiveCount(), 8U);
    }

    TEST_F(ClipParticleTest, NeitherASeekPastAShortStretchNorAMutedLayerFiresIt) {
        MakeOneShot(*_sparks, 4);
        const AnimationClip clip = ClipWith(ParticleSubTrack("child/Sparks", 0.5f, 0.01f));
        const auto handle = Play(clip);
        ASSERT_TRUE(handle->Seek(1.0f));
        Steps(8);
        const auto layer = Start(clip, 0.0f);
        ASSERT_TRUE(layer);
        Steps(8);
        EXPECT_EQ(_sparks->GetLiveCount(), 0U);
    }

    TEST_F(ClipParticleTest, PlayingAClipWithAParticleStretchAllocatesNothing) {
        Probe().recording = false;
        const auto handle = Play(Standard());
        Frames(1);
        ExpectNoAllocations([&] { Frames(3); });
        EXPECT_TRUE(_sparks->IsEmitting());
    }

}  // namespace BECore::Tests
