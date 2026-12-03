#include "SDLAudioBackend.h"

#include <BECore/Audio/AudioClip.h>
#include <Events/ApplicationEvents.h>
#include <Generated/SDLAudioBackend.gen.hpp>
#include <SDL3/SDL.h>
#include <climits>

namespace BECore {

    namespace {

        constexpr const char* kHeadlessAudioDriver = "dummy";
        constexpr size_t kSwapSamples = 1024;  // swapped on the stack per put

        /// The audio thread takes nothing from a stream while it is held
        class ScopedStreamLock {
        public:
            explicit ScopedStreamLock(SDL_AudioStream* stream) : _stream(stream) {
                SDL_LockAudioStream(_stream);
            }
            ~ScopedStreamLock() {
                SDL_UnlockAudioStream(_stream);
            }
            ScopedStreamLock(const ScopedStreamLock&) = delete;
            ScopedStreamLock& operator=(const ScopedStreamLock&) = delete;

        private:
            SDL_AudioStream* _stream;
        };

    }  // namespace

    SDLAudioBackend::~SDLAudioBackend() {
        Close();
    }

    SDL_AudioSpec SDLAudioBackend::InputSpecOf(const AudioFormat& format) {
        return SDL_AudioSpec{static_cast<SDL_AudioFormat>(SDL_AUDIO_F32 ^ SDL_AUDIO_MASK_BIG_ENDIAN), format.channels, static_cast<int>(format.sampleRate)};
    }

    bool SDLAudioBackend::PutSamples(SDL_AudioStream* stream, Span<const float> samples) {
        const ScopedStreamLock lock(stream);
        Array<uint32_t, kSwapSamples> swapped;
        while (!samples.empty()) {
            const size_t count = std::min(samples.size(), swapped.size());
            for (size_t index = 0; index < count; ++index) {
                swapped[index] = SDL_Swap32(std::bit_cast<uint32_t>(samples[index]));
            }
            if (!SDL_PutAudioStreamData(stream, swapped.data(), static_cast<int>(count * sizeof(uint32_t)))) {
                return false;
            }
            samples = samples.subspan(count);
        }
        return true;
    }

    bool SDLAudioBackend::Open(uint32_t voiceCount) {
        Close();
        // The driver is read when the audio subsystem starts, so the hint has to come first
        if (_headless) {
            SDL_SetHint(SDL_HINT_AUDIO_DRIVER, kHeadlessAudioDriver);
        }
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            LOG_WARNING("SDLAudioBackend: no audio subsystem: {}", SDL_GetError());
            Close();
            return false;
        }
        _subsystem = true;
        _device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
        if (_device == 0) {
            LOG_WARNING("SDLAudioBackend: no playback device: {}", SDL_GetError());
            Close();
            return false;
        }
        SDL_AudioSpec deviceSpec{};
        if (!SDL_GetAudioDeviceFormat(_device, &deviceSpec, nullptr)) {
            LOG_WARNING("SDLAudioBackend: the playback device has no format: {}", SDL_GetError());
            Close();
            return false;
        }
        _streams.reserve(voiceCount);
        for (uint32_t index = 0; index < voiceCount; ++index) {
            SDL_AudioStream* stream = SDL_CreateAudioStream(&deviceSpec, &deviceSpec);
            if (stream == nullptr) {
                LOG_WARNING("SDLAudioBackend: cannot make voice {}: {}", index, SDL_GetError());
                Close();
                return false;
            }
            _streams.push_back(stream);
        }
        _streamChannels.assign(voiceCount, 0);
        if (!SDL_BindAudioStreams(_device, _streams.data(), static_cast<int>(_streams.size()))) {
            LOG_WARNING("SDLAudioBackend: cannot bind the voices: {}", SDL_GetError());
            Close();
            return false;
        }
        if (!_subscribed) {
            Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &SDLAudioBackend::OnCleanUp>(this);
            _subscribed = true;
        }
        return true;
    }

    void SDLAudioBackend::Close() {
        for (SDL_AudioStream* stream : _streams) {
            SDL_DestroyAudioStream(stream);  // unbinds it too
        }
        _streams.clear();
        _streamChannels.clear();
        if (_device != 0) {
            SDL_CloseAudioDevice(_device);
            _device = 0;
        }
        if (_subsystem) {
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
            _subsystem = false;
        }
        if (_headless) {
            SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);  // the next backend picks its driver again
        }
    }

    uint32_t SDLAudioBackend::GetVoiceCount() const {
        return static_cast<uint32_t>(_streams.size());
    }

    bool SDLAudioBackend::Start(uint32_t voice, const AudioClip& clip, float gain) {
        if (voice >= _streams.size() || clip.GetSamples().empty()) {
            return false;
        }
        // SDL takes the byte count as an int: a clip of 2 GiB and more (about three hours of stereo at 48 kHz) cannot be put in one call
        if (clip.GetSamples().size_bytes() > static_cast<size_t>(INT_MAX)) {
            LOG_WARNING("SDLAudioBackend: '{}' is too long to play as one clip", clip.GetPath().ToStringView());
            return false;
        }
        _streamChannels[voice] = 0;
        SDL_AudioStream* stream = _streams[voice];
        const SDL_AudioSpec source = InputSpecOf(clip.GetFormat());
        const ScopedStreamLock lock(stream);
        const bool started = SDL_ClearAudioStream(stream) && SDL_SetAudioStreamFormat(stream, &source, nullptr) && SDL_SetAudioStreamGain(stream, gain) && PutSamples(stream, clip.GetSamples()) &&
                             SDL_FlushAudioStream(stream);
        if (!started) {
            LOG_WARNING("SDLAudioBackend: cannot start '{}' on voice {}: {}", clip.GetPath().ToStringView(), voice, SDL_GetError());
            SDL_ClearAudioStream(stream);
        }
        return started;
    }

    void SDLAudioBackend::Stop(uint32_t voice) {
        if (voice < _streams.size()) {
            SDL_ClearAudioStream(_streams[voice]);
        }
    }

    void SDLAudioBackend::SetGain(uint32_t voice, float gain) {
        if (voice < _streams.size()) {
            SDL_SetAudioStreamGain(_streams[voice], gain);
        }
    }

    bool SDLAudioBackend::IsPlaying(uint32_t voice) const {
        if (voice >= _streams.size()) {
            return false;
        }
        // Queued: put and not converted yet; available: converted and not taken by the device yet
        return SDL_GetAudioStreamQueued(_streams[voice]) > 0 || SDL_GetAudioStreamAvailable(_streams[voice]) > 0;
    }

    bool SDLAudioBackend::StartStream(uint32_t voice, AudioFormat format, float gain) {
        if (voice >= _streams.size() || format.channels == 0) {
            return false;
        }
        SDL_AudioStream* stream = _streams[voice];
        const SDL_AudioSpec source = InputSpecOf(format);
        if (!(SDL_ClearAudioStream(stream) && SDL_SetAudioStreamFormat(stream, &source, nullptr) && SDL_SetAudioStreamGain(stream, gain))) {
            LOG_WARNING("SDLAudioBackend: cannot start a stream on voice {}: {}", voice, SDL_GetError());
            _streamChannels[voice] = 0;
            return false;
        }
        _streamChannels[voice] = format.channels;
        return true;
    }

    bool SDLAudioBackend::QueueStream(uint32_t voice, Span<const float> samples) {
        if (voice >= _streams.size() || _streamChannels[voice] == 0 || samples.size_bytes() > static_cast<size_t>(INT_MAX)) {
            return false;
        }
        return PutSamples(_streams[voice], samples);
    }

    void SDLAudioBackend::EndStream(uint32_t voice) {
        if (voice < _streams.size()) {
            // The resampler keeps a few frames back until it knows no more come
            SDL_FlushAudioStream(_streams[voice]);
        }
    }

    uint64_t SDLAudioBackend::GetQueuedFrames(uint32_t voice) const {
        if (voice >= _streams.size() || _streamChannels[voice] == 0) {
            return 0;
        }
        // Queued is the input not converted yet, in the stream's input format; what is converted and waits for the device is a few ms more
        const int bytes = SDL_GetAudioStreamQueued(_streams[voice]);
        return bytes > 0 ? static_cast<uint64_t>(bytes) / (sizeof(float) * _streamChannels[voice]) : 0;
    }

    void SDLAudioBackend::SetSuspended(bool suspended) {
        if (_device == 0) {
            return;
        }
        // Android pauses SDL's devices by itself while the activity is paused; the call makes it the same on every platform
        const bool done = suspended ? SDL_PauseAudioDevice(_device) : SDL_ResumeAudioDevice(_device);
        if (!done) {
            LOG_WARNING("Audio: {} the output failed: {}", suspended ? "suspending" : "resuming", SDL_GetError());
        }
    }

    void SDLAudioBackend::OnCleanUp() {
        // Only closed: AudioManager still holds the backend (dropping it here would destroy the handler that runs), and a closed backend plays nothing
        Close();
    }

}  // namespace BECore
