#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioManager.h>
#include <Common/MachineProbes.h>
#include <Common/Printers.h>
#include <CoreSDL/SDLAudioBackend.h>
#include <SDL3/SDL.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kVoices = 4;
        // The dummy device takes samples in real time: the silence lasts so long that no stall of a loaded machine lets it play out
        // before the test looks, and its low rate keeps those minutes small in memory
        constexpr uint32_t kSilenceRate = 4000;
        constexpr uint32_t kSilenceSeconds = 300;
        constexpr AudioFormat kSilenceFormat{kSilenceRate, 1};

        IntrusivePtr<AudioClip> LongSilence() {
            DecodedAudio audio;
            audio.format = kSilenceFormat;
            audio.samples.assign(static_cast<size_t>(kSilenceRate) * kSilenceSeconds, 0.0f);
            return AudioClip::Create("test/silence.wav"_intern, std::move(audio));
        }

    }  // namespace

    /// SDL's dummy audio driver: a device with no sound card, so the backend runs on any machine and makes no noise
    class SDLAudioBackendTest : public ::testing::Test {
    protected:
        void SetUp() override {
            if (!HasDummyAudioDriver()) {
                GTEST_SKIP() << kNoDummyAudioDriverSkip;
            }
            backend = New<SDLAudioBackend>();
            backend->SetHeadless(true);
            ASSERT_TRUE(backend->Open(kVoices)) << SDL_GetError();
        }

        void TearDown() override {
            if (backend) {
                backend->Close();
            }
        }

        IntrusivePtr<SDLAudioBackend> backend;
        IntrusivePtr<AudioClip> clip = LongSilence();
    };

    TEST(SDLAudioStreamGainTest, TheGainReachesEverySampleAtEveryRateAndChannelCount) {
        constexpr float kGain = 0.1f;
        constexpr int kDeviceRate = 48000;
        constexpr int kDeviceChannels = 2;
        constexpr size_t kReadFrames = 480;
        const SDL_AudioSpec device{SDL_AUDIO_F32, kDeviceChannels, kDeviceRate};
        for (const uint32_t rate : {22050u, 44100u, 48000u, 96000u}) {
            for (const uint8_t channels : {uint8_t{1}, uint8_t{2}}) {
                SCOPED_TRACE(::testing::Message() << rate << " Hz, channels " << int{channels});
                const SDL_AudioSpec input = SDLAudioBackend::InputSpecOf(AudioFormat{rate, channels});
                SDL_AudioStream* stream = SDL_CreateAudioStream(&input, &device);
                ASSERT_NE(stream, nullptr) << SDL_GetError();
                EXPECT_TRUE(SDL_SetAudioStreamGain(stream, kGain));
                EXPECT_TRUE(SDLAudioBackend::PutSamples(stream, Vector<float>(static_cast<size_t>(rate / 5) * channels, 1.0f)));
                EXPECT_TRUE(SDL_FlushAudioStream(stream));

                float peak = 0.0f;
                size_t samples = 0;
                size_t atGain = 0;
                Array<float, kReadFrames * kDeviceChannels> out{};
                int bytes = 0;
                while ((bytes = SDL_GetAudioStreamData(stream, out.data(), static_cast<int>(sizeof(float) * out.size()))) > 0) {
                    const size_t count = static_cast<size_t>(bytes) / sizeof(float);
                    for (size_t index = 0; index < count; ++index) {
                        peak = std::max(peak, std::abs(out[index]));
                        atGain += std::abs(out[index] - kGain) < kGain * 0.05f ? 1u : 0u;
                    }
                    samples += count;
                }
                SDL_DestroyAudioStream(stream);
                EXPECT_LT(peak, kGain * 1.5f) << "a part played without the gain (the resampler overshoots a little at an edge)";
                EXPECT_GT(samples, size_t{kDeviceRate / 5} * kDeviceChannels * 9 / 10);
                EXPECT_GT(atGain, samples * 9 / 10);
            }
        }
    }

    TEST_F(SDLAudioBackendTest, OpenMakesTheVoices) {
        EXPECT_EQ(backend->GetVoiceCount(), kVoices);
        for (uint32_t voice = 0; voice < kVoices; ++voice) {
            EXPECT_FALSE(backend->IsPlaying(voice));
        }
    }

    TEST_F(SDLAudioBackendTest, AStartedVoicePlaysUntilItIsStopped) {
        ASSERT_TRUE(backend->Start(1, *clip, 0.5f));
        EXPECT_TRUE(backend->IsPlaying(1));
        EXPECT_FALSE(backend->IsPlaying(0));
        backend->SetGain(1, 0.25f);
        backend->Stop(1);
        EXPECT_FALSE(backend->IsPlaying(1));
    }

    TEST_F(SDLAudioBackendTest, AStartReplacesWhatTheVoicePlayed) {
        ASSERT_TRUE(backend->Start(0, *clip, 1.0f));
        ASSERT_TRUE(backend->Start(0, *clip, 1.0f));
        EXPECT_TRUE(backend->IsPlaying(0));
    }

    TEST_F(SDLAudioBackendTest, AVoiceOutOfRangeOrAnEmptyClipIsRefused) {
        EXPECT_FALSE(backend->Start(kVoices, *clip, 1.0f));
        EXPECT_FALSE(backend->Start(0, *AudioClip::CreateFailed("test/failed.wav"_intern), 1.0f));
        EXPECT_FALSE(backend->IsPlaying(kVoices));
        backend->Stop(kVoices);
        backend->SetGain(kVoices, 1.0f);
    }

    TEST_F(SDLAudioBackendTest, CloseLeavesNoVoiceAndOpenWorksAgain) {
        backend->Close();
        EXPECT_EQ(backend->GetVoiceCount(), 0u);
        EXPECT_FALSE(backend->Start(0, *clip, 1.0f));
        ASSERT_TRUE(backend->Open(2));
        EXPECT_EQ(backend->GetVoiceCount(), 2u);
    }

    TEST_F(SDLAudioBackendTest, TheManagerPlaysThroughIt) {
        backend->Close();
        AudioManager manager;
        AudioSettings settings;
        settings._voices = kVoices;
        manager.Initialize(settings);
        manager.SetBackend(backend);
        ASSERT_EQ(manager.GetBackend().Get(), backend.Get());
        const AudioHandle handle = manager.Play(*clip, AudioBus::Sfx);
        EXPECT_TRUE(manager.IsPlaying(handle));
        manager.Stop(handle);
        EXPECT_FALSE(manager.IsPlaying(handle));
        manager.Shutdown();
    }

    TEST_F(SDLAudioBackendTest, AStreamTakesSamplesPartByPartAndPlaysOutAfterItsEnd) {
        ASSERT_TRUE(backend->StartStream(2, kSilenceFormat, 0.5f));
        EXPECT_EQ(backend->GetQueuedFrames(2), 0u);
        const Vector<float> part(static_cast<size_t>(kSilenceRate) * kSilenceSeconds, 0.0f);
        ASSERT_TRUE(backend->QueueStream(2, part));
        EXPECT_GT(backend->GetQueuedFrames(2), 0u);
        EXPECT_TRUE(backend->IsPlaying(2));
        backend->EndStream(2);
        EXPECT_TRUE(backend->IsPlaying(2));
        backend->Stop(2);
        EXPECT_EQ(backend->GetQueuedFrames(2), 0u);
        EXPECT_FALSE(backend->IsPlaying(2));
    }

    TEST_F(SDLAudioBackendTest, AClipAfterAStreamOnTheSameVoiceIsNotAStream) {
        ASSERT_TRUE(backend->StartStream(0, AudioFormat{22050, 1}, 1.0f));
        ASSERT_TRUE(backend->Start(0, *clip, 1.0f));
        EXPECT_EQ(backend->GetQueuedFrames(0), 0u);
        EXPECT_FALSE(backend->QueueStream(0, Vector<float>(4, 0.0f)));
    }

    TEST_F(SDLAudioBackendTest, AStreamOutOfRangeIsRefused) {
        EXPECT_FALSE(backend->StartStream(kVoices, AudioFormat{22050, 1}, 1.0f));
        EXPECT_FALSE(backend->StartStream(0, AudioFormat{22050, 0}, 1.0f));
        EXPECT_FALSE(backend->QueueStream(kVoices, Vector<float>(4, 0.0f)));
        EXPECT_FALSE(backend->QueueStream(1, Vector<float>(4, 0.0f))) << "not started as a stream";
        backend->EndStream(kVoices);
        EXPECT_EQ(backend->GetQueuedFrames(kVoices), 0u);
    }

}  // namespace BECore::Tests
