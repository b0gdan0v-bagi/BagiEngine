#include <BECore/Audio/AudioDecode.h>
#include <BECore/AudioTestSupport.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(AudioOggLimitTest, AClipOverTheFrameLimitIsRefused) {
        const Vector<uint8_t> bytes = ReadFileBytes(AudioFixtureFolder() / "stereo-tone.ogg");
        const AudioDecodeResult whole = DecodeOgg(bytes);
        ASSERT_TRUE(whole.has_value());
        const size_t frames = whole->GetFrameCount();

        const AudioDecodeResult exact = DecodeOgg(bytes, kOggDecoderScratchBytes, frames);
        ASSERT_TRUE(exact.has_value());
        EXPECT_EQ(exact->samples, whole->samples);

        const AudioDecodeResult over = DecodeOgg(bytes, kOggDecoderScratchBytes, frames - 1);
        ASSERT_FALSE(over.has_value());
        EXPECT_EQ(over.error(), Format("longer than {} frames", frames - 1));
    }

}  // namespace BECore::Tests
