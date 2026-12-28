#include <BECore/Audio/AudioDecode.h>
#include <BECore/AudioTestSupport.h>
#include <Common/TestFiles.h>
#include <algorithm>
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

    TEST(AudioOggLimitTest, ACommentHeaderThatLiesAboutItsLengthsIsSkipped) {
        const Vector<uint8_t> bytes = ReadFileBytes(AudioFixtureFolder() / "stereo-tone.ogg");
        const AudioDecodeResult whole = DecodeOgg(bytes);
        ASSERT_TRUE(whole.has_value());

        // The comment packet: its type, "vorbis", the length of the vendor string, the string, the number of comments
        constexpr StringView kCommentStart = "\x03vorbis";
        Vector<uint8_t> lying = bytes;
        const auto found = std::search(lying.begin(), lying.end(), kCommentStart.begin(), kCommentStart.end());
        ASSERT_NE(found, lying.end());
        const auto vendorLength = found + kCommentStart.size();
        const uint32_t vendorBytes = *vendorLength;
        const auto commentCount = vendorLength + sizeof(uint32_t) + vendorBytes;
        std::fill_n(commentCount, sizeof(uint32_t), uint8_t{0x7F});

        const AudioDecodeResult decoded = DecodeOgg(lying);
        ASSERT_TRUE(decoded.has_value()) << decoded.error().c_str();
        EXPECT_EQ(decoded->samples, whole->samples);
        EXPECT_TRUE(OpenAudioStream(lying).has_value());
    }

    TEST(AudioOggLimitTest, APageWithASamplePositionNoSoundHasIsRefused) {
        Vector<uint8_t> bytes = ReadFileBytes(AudioFixtureFolder() / "stereo-tone.ogg");
        constexpr StringView kPage = "OggS";
        const auto lastPage = std::find_end(bytes.begin(), bytes.end(), kPage.begin(), kPage.end());
        ASSERT_NE(lastPage, bytes.end());
        // The position is the eight bytes after the capture pattern, the version and the flags: the largest negative one
        constexpr size_t kPositionOffset = 6;
        std::fill_n(lastPage + kPositionOffset, sizeof(uint64_t) - 1, uint8_t{0});
        *(lastPage + kPositionOffset + sizeof(uint64_t) - 1) = 0x80;

        EXPECT_FALSE(DecodeOgg(bytes).has_value());
        EXPECT_FALSE(OpenAudioStream(bytes).has_value());
    }

}  // namespace BECore::Tests
