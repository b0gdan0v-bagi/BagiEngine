// The music voices under random operations: tracks that start, fade, replace one another and stop, frames of any length with a device that drains the
// streams, and effects beside them. The single cases are in AudioMusicTest.cpp; here the invariants hold after every step of a seeded sequence.

#include <BECore/Audio/AudioManager.h>
#include <BECore/AudioTestSupport.h>
#include <BECore/FakeAudioBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/SeededSequence.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint64_t kSeeds[] = {1, 7, 42, 1234, 99991};
        constexpr size_t kStepsPerSeed = 400;
        constexpr uint32_t kEffectVoices = 2;
        constexpr const char* kMountPoint = "test_audio_music_sequence";

        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        constexpr float kFades[] = {0.0f, 0.1f, 0.5f, 2.0f, 5.0f, -1.0f, kNaN, kInfinity};
        constexpr float kVolumes[] = {0.0f, 0.3f, 1.0f, 2.0f, -1.0f, kNaN};
        constexpr float kFrames[] = {0.0f, 0.016f, 0.1f, 0.3f, 1.0f, 6.0f};

        /// Sums of frame times are not exact, so a fade is checked as over only this much after its end
        constexpr float kFadeMargin = 0.001f;

        /// Keeps the calls no state of the fake shows afterwards
        class WatchedBackend : public FakeAudioBackend {
        public:
            uint32_t badGains = 0;
            uint32_t takenWhilePlaying = 0;

            bool Start(uint32_t voice, const AudioClip& clip, float gain) override {
                Watch(gain);
                return FakeAudioBackend::Start(voice, clip, gain);
            }

            bool StartStream(uint32_t voice, AudioFormat format, float gain) override {
                Watch(gain);
                if (IsPlaying(voice)) {
                    ++takenWhilePlaying;
                }
                return FakeAudioBackend::StartStream(voice, format, gain);
            }

            void SetGain(uint32_t voice, float gain) override {
                Watch(gain);
                FakeAudioBackend::SetGain(voice, gain);
            }

        private:
            void Watch(float gain) {
                if (!(gain >= 0.0f && gain <= 1.0f)) {
                    ++badGains;
                }
            }
        };

        /// What the sequences have to reach
        struct Reached {
            size_t endedUnderAFade = 0;  // a track that played out while it still faded in
            size_t twoTracks = 0;
            size_t stoppedByTime = 0;  // the frames after a StopMusic() passed its fade
        };

        class Sequence {
        public:
            Sequence(uint64_t seed, Reached& reached) : _random(seed), _reached(reached), _clip(MakeTestClip("test/effect.wav"_intern)) {
                AudioSettings settings;
                settings._voices = kEffectVoices;
                _manager.Initialize(settings);
                _backend = New<WatchedBackend>();
                _manager.SetBackend(_backend);
            }

            ~Sequence() {
                _manager.Shutdown();
            }

            void Step() {
                switch (_random.Below(10)) {
                    case 0:
                    case 1:
                    case 2:
                        PlayMusic();
                        break;
                    case 3:
                        StopMusic();
                        break;
                    case 4:
                        if (_random.Chance(1, 3)) {
                            StopAll();
                        } else {
                            PlayEffect();
                        }
                        break;
                    default:
                        Frame();
                        break;
                }
                Check();
            }

            [[nodiscard]] const String& Steps() const {
                return _steps;
            }

        private:
            static float Clamped(float volume) {
                return volume > 0.0f ? eastl::min(volume, 1.0f) : 0.0f;
            }

            void Note(StringView step) {
                _steps.append(step.data(), step.size());
                _steps.push_back('\n');
            }

            void PlayMusic() {
                const bool jingle = _random.Chance(1, 2);
                const PoolString path = PoolString::Intern(Format("{}/{}", kMountPoint, jingle ? "mono-blip.wav" : "stereo-tone.ogg"));
                const float volume = _random.Pick(kVolumes);
                const bool loop = _random.Chance(1, 2);
                const float fade = _random.Pick(kFades);
                Note(Format("play {} volume {} loop {} fade {}", jingle ? "the jingle" : "the tone", volume, loop, fade));

                EXPECT_TRUE(_manager.PlayMusic(path, volume, loop, fade));
                _stopFade.reset();

                const AudioMusicState state = _manager.GetMusicState();
                EXPECT_TRUE(state.playing);
                EXPECT_EQ(state.clip, path);
                EXPECT_EQ(state.loop, loop);
                EXPECT_FLOAT_EQ(state.volume, Clamped(volume));
            }

            void StopMusic() {
                const float fade = _random.Pick(kFades);
                Note(Format("stop with a fade of {}", fade));
                _manager.StopMusic(fade);
                // The same rule as the manager's: what is not a finite positive time stops at once
                _stopFade = std::isfinite(fade) && fade > 0.0f ? fade : 0.0f;
                _sinceStop = 0.0f;
            }

            void StopAll() {
                Note("stop all");
                _manager.StopAll();
                _stopFade = 0.0f;
                _sinceStop = 0.0f;
                for (uint32_t voice = 0; voice < _backend->GetVoiceCount(); ++voice) {
                    EXPECT_FALSE(_backend->IsPlaying(voice)) << "voice " << voice << " after a stop all";
                }
                EXPECT_EQ(_manager.GetPlayingCount(), 0u);
            }

            void PlayEffect() {
                if (_random.Chance(1, 3)) {
                    const uint32_t voice = static_cast<uint32_t>(_random.Below(kEffectVoices));
                    Note(Format("the effect of voice {} ends", voice));
                    _backend->playing[voice] = false;
                    return;
                }
                const float volume = _random.Pick(kVolumes);
                Note(Format("an effect of volume {}", volume));
                _manager.Play(*_clip, AudioBus::Sfx, volume);
            }

            void Frame() {
                const float seconds = _random.Pick(kFrames);
                Note(Format("a frame of {}", seconds));
                const AudioMusicState before = _manager.GetMusicState();
                for (uint32_t voice = kEffectVoices; voice < _backend->GetVoiceCount(); ++voice) {
                    if (_backend->IsPlaying(voice)) {
                        _backend->Drain(voice, static_cast<uint64_t>(seconds * static_cast<float>(_backend->streamFormats[voice].sampleRate)));
                    }
                }
                _manager.Update(seconds);

                // The current track fades out only after a stop
                if (!_stopFade && before.playing && before.fading && !_manager.GetMusicState().playing) {
                    ++_reached.endedUnderAFade;
                }
                if (_stopFade) {
                    _sinceStop += seconds;
                }
                // Between frames a drained track may still be held; an Update() lets it go
                if (_manager.IsStreamingMusic()) {
                    EXPECT_GT(PlayingMusicVoices(), 0u) << "a track without a stream is held";
                }
            }

            [[nodiscard]] uint32_t PlayingMusicVoices() const {
                uint32_t playing = 0;
                for (uint32_t voice = kEffectVoices; voice < _backend->GetVoiceCount(); ++voice) {
                    playing += _backend->IsPlaying(voice) ? 1u : 0u;
                }
                return playing;
            }

            void Check() {
                EXPECT_EQ(_backend->GetVoiceCount(), kEffectVoices + kMusicVoices);
                EXPECT_EQ(_manager.GetEffectVoiceCount(), kEffectVoices);
                for (; _checkedStreams < _backend->streamStarts.size(); ++_checkedStreams) {
                    EXPECT_GE(_backend->streamStarts[_checkedStreams], kEffectVoices) << "music on a voice of the effects";
                }
                for (; _checkedStarts < _backend->starts.size(); ++_checkedStarts) {
                    EXPECT_LT(_backend->starts[_checkedStarts], kEffectVoices) << "an effect on a music voice";
                }
                EXPECT_EQ(_backend->takenWhilePlaying, 0u) << "a new track on a voice whose track was not stopped";
                EXPECT_EQ(_backend->badGains, 0u);

                const uint32_t playing = PlayingMusicVoices();
                if (!_manager.IsStreamingMusic()) {
                    EXPECT_EQ(playing, 0u) << "a stream that nothing holds";
                    EXPECT_FALSE(_manager.GetMusicState().playing);
                    EXPECT_FALSE(_manager.IsFadingMusic());
                }
                if (playing == kMusicVoices) {
                    ++_reached.twoTracks;
                }
                if (_stopFade && _sinceStop >= *_stopFade * (1.0f + kFadeMargin)) {
                    EXPECT_EQ(playing, 0u) << "streams after the fade of a stop";
                    EXPECT_FALSE(_manager.IsStreamingMusic()) << "a track after the fade of a stop";
                    if (*_stopFade > 0.0f) {
                        ++_reached.stoppedByTime;
                    }
                }
            }

            SeededSequence _random;
            Reached& _reached;
            IntrusivePtr<AudioClip> _clip;
            AudioManager _manager;
            IntrusivePtr<WatchedBackend> _backend;
            Optional<float> _stopFade;  // of the last stop, while no track was asked for since
            float _sinceStop = 0.0f;    // the frame time after that stop
            size_t _checkedStreams = 0;
            size_t _checkedStarts = 0;
            String _steps;
        };

    }  // namespace

    class AudioMusicSequenceTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kMountPoint), AudioFixtureFolder()));
        }

        void TearDown() override {
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kMountPoint));
        }
    };

    TEST_F(AudioMusicSequenceTest, AnyOrderOfTracksStopsAndFramesKeepsTheVoices) {
        Reached reached;
        for (const uint64_t seed : kSeeds) {
            Sequence sequence(seed, reached);
            for (size_t step = 0; step < kStepsPerSeed; ++step) {
                sequence.Step();
                if (HasFailure()) {
                    FAIL() << "seed " << seed << ", step " << step << ", the steps:\n" << sequence.Steps().c_str();
                }
            }
        }
        EXPECT_GT(reached.endedUnderAFade, 0u);
        EXPECT_GT(reached.twoTracks, 0u);
        EXPECT_GT(reached.stoppedByTime, 0u);
    }

}  // namespace BECore::Tests
