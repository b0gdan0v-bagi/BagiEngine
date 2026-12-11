// The `Sound` sub-track of an AnimationClip (BECore/Clips/ClipBinder): a sound is asked of the audio manager at its time, once per iteration, and
// only then; CheckClip finds a sound file that is not there.

#include <BECore/Audio/AudioManager.h>
#include <BECore/AudioTestSupport.h>
#include <BECore/ClipMixFixture.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FakeAudioBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMountPoint = "test_clip_sound";
        constexpr const char* kBadMountPoint = "test_clip_sound_bad";
        constexpr const char* kBlip = "test_clip_sound/mono-blip.wav";
        constexpr const char* kMissing = "test_clip_sound/missing.wav";
        constexpr const char* kBroken = "test_clip_sound_bad/broken.wav";

        /// @p runs as a list: each pair is a number of requests and for how many frames the count stays there
        Vector<uint64_t> Runs(std::initializer_list<Pair<uint64_t, int>> runs) {
            Vector<uint64_t> counts;
            for (const auto& [requests, frames] : runs) {
                counts.insert(counts.end(), static_cast<size_t>(frames), requests);
            }
            return counts;
        }

    }  // namespace

    class ClipSoundTest : public ClipMixFixture {
    protected:
        void SetUp() override {
            ClipMixFixture::SetUp();
            _folder = TestTempDirectory("clip_sound");
            MakeEmptyDirectory(_folder);
            WriteFile(_folder / "broken.wav", "this is not a sound");
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kMountPoint), AudioFixtureFolder()));
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kBadMountPoint), _folder));
            _backend = New<FakeAudioBackend>();
            CoreManager::GetAudio().SetBackend(_backend);
            ASSERT_TRUE(CoreManager::GetAudio().GetBackend());
            _requestsBefore = CoreManager::GetAudio().GetRequestCount();
        }

        void TearDown() override {
            _configs.reset();
            CoreManager::GetAudio().Shutdown();
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kMountPoint));
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kBadMountPoint));
            RemoveDirectory(_folder);
            ClipMixFixture::TearDown();
        }

        /// How many sounds the clips of the case have asked for
        uint64_t Requests() const {
            return CoreManager::GetAudio().GetRequestCount() - _requestsBefore;
        }

        /// A clip of two seconds with @p subTrack in it
        static AnimationClip ClipWith(const ClipSubTrack& subTrack) {
            AnimationClip clip = Speed(0.0f, 8.0f, 2.0f);
            clip.subTracks = {subTrack};
            return clip;
        }

        IntrusivePtr<TweenHandle> Play(const AnimationClip& clip, ClipBindReport* report = nullptr) {
            return PlayClip(_tweens, *_node, clip, {.name = "Pulse", .configs = _configs.get()}, report);
        }

        void Provide(const Vector<Pair<String, String>>& clips) {
            Path configs = _folder / "config";
            MakeEmptyDirectory(configs);
            for (const auto& [name, text] : clips) {
                WriteFile(configs / Format("{}.xml", name), text);
            }
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, configs));
            _configs = MakeUnique<ConfigManager>(_fileSystem);
            _configs->Initialize();
        }

        /// The sounds asked for after each of @p count frames, as the number of requests so far
        Vector<uint64_t> RequestsPerFrame(int count) {
            Vector<uint64_t> seen;
            for (int frame = 0; frame < count; ++frame) {
                Frames(1);
                seen.push_back(Requests());
            }
            return seen;
        }

        Path _folder;
        FileSystem _fileSystem;
        UniquePtr<ConfigManager> _configs;
        IntrusivePtr<FakeAudioBackend> _backend;
        uint64_t _requestsBefore = 0;
    };

    TEST_F(ClipSoundTest, TheSoundIsAskedForOnceAtItsTimeOnTheEffectsBusWithItsVolume) {
        ClipBindReport report;
        const auto handle = Play(ClipWith(SoundSubTrack(kBlip, 0.5f, 0.5f)), &report);
        EXPECT_EQ(report.sounds, 1U);
        EXPECT_EQ(report.subSkipped, 0U);
        EXPECT_EQ(RequestsPerFrame(8), (Runs({{0, 1}, {1, 7}})));
        const AudioPlayRecord record = LastRecord(CoreManager::GetAudio());
        EXPECT_EQ(record.clip, PoolString::Intern(kBlip));
        EXPECT_EQ(record.bus, AudioBus::Sfx);
        EXPECT_EQ(record.volume, 0.5f);
        EXPECT_TRUE(record.played);
        EXPECT_EQ(_backend->starts.size(), 1U);
    }

    TEST_F(ClipSoundTest, ARepeatAsksOncePerIterationAndAYoyosBackwardLegAtTheMirroredTime) {
        AnimationClip repeated = ClipWith(SoundSubTrack(kBlip, 0.5f));
        repeated.repeat = 2;
        const auto plain = Play(repeated);
        EXPECT_EQ(RequestsPerFrame(16), (Runs({{0, 1}, {1, 8}, {2, 7}})));
        EXPECT_TRUE(plain->IsFinished());

        _requestsBefore = CoreManager::GetAudio().GetRequestCount();
        AnimationClip mirrored = ClipWith(SoundSubTrack(kBlip, 0.5f));
        mirrored.repeat = 2;
        mirrored.yoyo = true;
        const auto yoyo = Play(mirrored);
        // The backward leg runs from 2 to 4, and the sound is at 2 + (2 - 0.5) = 3.5
        EXPECT_EQ(RequestsPerFrame(16), (Runs({{0, 1}, {1, 12}, {2, 3}})));
    }

    TEST_F(ClipSoundTest, ASeekIsALookAndTheSoundsAtOrBeforeItCountAsPlayed) {
        const auto handle = Play(ClipWith(SoundSubTrack(kBlip, 0.5f)));
        ASSERT_TRUE(handle->Seek(1.0f));
        EXPECT_EQ(Requests(), 0U);
        Frames(2);
        EXPECT_EQ(Requests(), 0U);

        _requestsBefore = CoreManager::GetAudio().GetRequestCount();
        const auto again = Play(ClipWith(SoundSubTrack(kBlip, 0.5f)));
        ASSERT_TRUE(again->Seek(0.25f));
        EXPECT_EQ(Requests(), 0U);
        Frames(1);
        EXPECT_EQ(Requests(), 1U) << "playing on from 0.25 passes 0.5";
    }

    TEST_F(ClipSoundTest, ALayerAtWeightZeroIsSilentAndHeardAtTheNextIterationOnceItHasWeight) {
        AnimationClip clip = ClipWith(SoundSubTrack(kBlip, 0.5f));
        clip.repeat = 2;
        const auto layer = Start(clip, 0.0f);
        ASSERT_TRUE(layer);
        Frames(8);
        EXPECT_EQ(Requests(), 0U);
        ASSERT_TRUE(_mixer->SetWeight(*layer, 1.0f));
        Frames(8);
        EXPECT_EQ(Requests(), 1U);
    }

    TEST_F(ClipSoundTest, AMissingFileIsOneErrorAndTheRestPlays) {
        AnimationClip clip = ClipWith(SoundSubTrack(kMissing, 0.25f));
        clip.subTracks.push_back(SoundSubTrack(kBlip, 0.25f));
        const LogRecorder log;
        ClipBindReport report;
        const auto handle = Play(clip, &report);
        LogEvent::Flush();
        EXPECT_EQ(report.sounds, 1U);
        EXPECT_EQ(report.subSkipped, 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Pulse': sub-track 0 ('test_clip_sound/missing.wav'): there is no such sound file"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Pulse'"}), 1U);
        Frames(2);
        EXPECT_EQ(Requests(), 1U);
        EXPECT_EQ(LastRecord(CoreManager::GetAudio()).clip, PoolString::Intern(kBlip));
    }

    TEST_F(ClipSoundTest, AFileThatDoesNotDecodeIsOneErrorOfTheClipAndSkipped) {
        const LogRecorder log;
        ClipBindReport report;
        const auto handle = Play(ClipWith(SoundSubTrack(kBroken, 0.25f)), &report);
        LogEvent::Flush();
        EXPECT_EQ(report.sounds, 0U);
        EXPECT_EQ(report.subSkipped, 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'Pulse': sub-track 0 ('test_clip_sound_bad/broken.wav')"}), 1U);
        Frames(4);
        EXPECT_EQ(Requests(), 0U);
    }

    TEST_F(ClipSoundTest, ANestedClipsSoundTakesTimeOverItsSpeed) {
        ASSERT_NO_FATAL_FAILURE(Provide({{"Nested", Format(R"(<Clip><subTracks><subTrack kind="Sound" target="{}" start="1"/></subTracks></Clip>)", kBlip)}}));
        AnimationClip parent = Speed(0.0f, 8.0f, 2.0f);
        parent.subTracks = {SubTrack("Nested", 0.0f, 2.0f)};
        ClipBindReport report;
        const auto handle = Play(parent, &report);
        EXPECT_EQ(report.sounds, 1U);
        EXPECT_EQ(RequestsPerFrame(3), (Runs({{0, 1}, {1, 2}}))) << "the nested 1 second is half a second of the parent";
    }

    TEST_F(ClipSoundTest, CheckClipReportsAMissingSoundAndAnUnresolvedParticleTargetInOneRun) {
        AnimationClip clip = ClipWith(SoundSubTrack(kBlip, 0.0f));
        clip.subTracks.push_back(SoundSubTrack(kMissing, 0.0f));
        clip.subTracks.push_back(ParticleSubTrack("child/Ghost", 0.0f, 1.0f));
        const Vector<ClipTrackFault> faults = CheckClip(*_node, clip);
        ASSERT_EQ(faults.size(), 2U);
        EXPECT_EQ(faults[0].track, ClipTrackFault::kNone);
        EXPECT_EQ(faults[0].subTrack, 1U);
        EXPECT_EQ(faults[0].path, kMissing);
        EXPECT_EQ(faults[0].reason, "there is no such sound file");
        EXPECT_EQ(faults[1].subTrack, 2U);
        EXPECT_EQ(faults[1].path, "child/Ghost");
        EXPECT_EQ(Requests(), 0U) << "a check plays nothing";
    }

    TEST_F(ClipSoundTest, PlayingASoundAllocatesNothing) {
        CoreManager::GetAudio().Shutdown();  // no backend: the request is recorded and nothing else happens
        Probe().recording = false;
        const auto handle = Play(ClipWith(SoundSubTrack(kBlip, 0.5f)));
        Frames(1);
        ExpectNoAllocations([&] { Frames(3); });
        EXPECT_EQ(Requests(), 1U);
    }

}  // namespace BECore::Tests
