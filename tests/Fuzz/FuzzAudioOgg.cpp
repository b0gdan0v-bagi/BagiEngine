#include <BECore/Audio/AudioDecode.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>
#include <cmath>

namespace BECore::Fuzz {

    namespace {

        /// A packet of a few bytes may stand for thousands of samples: the target bounds the decode, as the engine's default does
        constexpr size_t kMaxFrames = 1U << 16U;

        /// The chunk the stream is read in: not a divisor of a Vorbis block size, so a read ends inside a block
        constexpr size_t kStreamChunkFrames = 1000;

        /// A stream has no length limit, so the target stops reading by itself
        constexpr size_t kMaxStreamReads = 64;

        /// No scratch buffer, so the decoder is the heap one
        constexpr size_t kNoScratchBytes = 0;

        void CheckFormat(AudioFormat format) {
            FUZZ_CHECK(format.channels >= 1 && format.channels <= kMaxAudioChannels);
            FUZZ_CHECK(format.sampleRate >= kMinAudioSampleRate && format.sampleRate <= kMaxAudioSampleRate);
        }

        void CheckFinite(Span<const float> samples) {
            for (const float sample : samples) {
                FUZZ_CHECK(std::isfinite(sample));
            }
        }

        void CheckStream(IAudioSampleSource& stream) {
            const AudioFormat format = stream.GetFormat();
            CheckFormat(format);
            Vector<float> chunk(kStreamChunkFrames * format.channels);
            const auto read = [&]() {
                const size_t frames = stream.Read(chunk);
                FUZZ_CHECK(frames <= kStreamChunkFrames);
                CheckFinite(Span<const float>(chunk.data(), frames * format.channels));
                return frames;
            };
            for (size_t i = 0; i < kMaxStreamReads && read() > 0; ++i) {
            }
            if (stream.Rewind()) {
                read();
            }
        }

    }  // namespace

    void FuzzAudioOgg(const uint8_t* data, size_t size) {
        const Span<const uint8_t> bytes(data, size);
        const AudioDecodeResult onScratch = DecodeOgg(bytes, kOggDecoderScratchBytes, kMaxFrames);
        const AudioDecodeResult onHeap = DecodeOgg(bytes, kNoScratchBytes, kMaxFrames);

        // The same bytes give the same sound wherever the decoder lives: a difference is memory read before it was written
        FUZZ_CHECK(onScratch.has_value() == onHeap.has_value());
        if (onScratch) {
            CheckFormat(onScratch->format);
            FUZZ_CHECK(!onScratch->samples.empty());
            FUZZ_CHECK(onScratch->samples.size() % onScratch->format.channels == 0);
            FUZZ_CHECK(onScratch->GetFrameCount() <= kMaxFrames);
            CheckFinite(onScratch->samples);
            FUZZ_CHECK(onHeap->format == onScratch->format);
            FUZZ_CHECK(onHeap->samples == onScratch->samples);
        } else {
            FUZZ_CHECK(!onScratch.error().empty());
            FUZZ_CHECK(onScratch.error().size() <= kMaxRefusalBytes);
        }

        auto stream = OpenAudioStream(Vector<uint8_t>(bytes.begin(), bytes.end()));
        if (stream) {
            CheckStream(**stream);
        } else {
            FUZZ_CHECK(!stream.error().empty());
            FUZZ_CHECK(stream.error().size() <= kMaxRefusalBytes);
        }
    }

}  // namespace BECore::Fuzz
