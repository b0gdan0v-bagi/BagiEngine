#include <Common/Printers.h>
#include <Common/Require.h>
#include <CoreSDL/ImageFile.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderPictures.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderPng.h>
#include <random>

namespace BECore::Tests {

    namespace {

        /// Noise, a flat run and a repeated row, so literals of every value, matches of the longest length and far ones all occur
        Vector<uint8_t> Mixed(uint32_t width, uint32_t height, uint32_t channels) {
            std::mt19937 random(7);
            const size_t stride = static_cast<size_t>(width) * channels;
            Vector<uint8_t> pixels(stride * height, 0);
            for (size_t i = 0; i < pixels.size() / 3; ++i) {
                pixels[i] = static_cast<uint8_t>(random() & 0xFF);
            }
            for (uint32_t y = height * 2 / 3; y < height; ++y) {
                std::copy_n(pixels.begin() + static_cast<size_t>(y % 7) * stride, stride, pixels.begin() + static_cast<size_t>(y) * stride);
            }
            return pixels;
        }

        uint8_t ColourTypeOf(const Vector<uint8_t>& png) {
            constexpr size_t kColourTypeOffset = 25;
            return png.size() > kColourTypeOffset ? png[kColourTypeOffset] : uint8_t{0xFF};
        }

        ArtGenOrderPicture PictureOf(const char* path, uint32_t width, uint32_t height, uint32_t channels, const Vector<uint8_t>& pixels) {
            return {String(path), EncodeArtGenOrderPng(width, height, channels, pixels), width, height};
        }

    }  // namespace

    TEST(ArtGenOrderPicturesTest, TheEnginesReaderReadsBackWhatIsWritten) {
        for (const uint32_t channels : {1u, 3u, 4u}) {
            constexpr uint32_t kWidth = 301;
            constexpr uint32_t kHeight = 203;
            const Vector<uint8_t> pixels = Mixed(kWidth, kHeight, channels);
            const Vector<uint8_t> png = EncodeArtGenOrderPng(kWidth, kHeight, channels, pixels);

            const RgbaImage read = Require(DecodePngImage(png, kWidth));
            ASSERT_EQ(read.width, kWidth);
            ASSERT_EQ(read.height, kHeight);
            Vector<uint8_t> expected;
            for (size_t i = 0; i < pixels.size(); i += channels) {
                const bool grey = channels == 1;
                expected.insert(expected.end(), {pixels[i], pixels[grey ? i : i + 1], pixels[grey ? i : i + 2], channels == 4 ? pixels[i + 3] : uint8_t{255}});
            }
            EXPECT_TRUE(read.pixels == expected) << channels << " channels";
            // The checksum of the empty last chunk is a constant of the format, which other readers than ours hold a file to
            const Array<uint8_t, 4> end{0xAE, 0x42, 0x60, 0x82};
            EXPECT_TRUE(std::equal(end.begin(), end.end(), png.end() - end.size()));
        }
    }

    TEST(ArtGenOrderPicturesTest, TheLargestPictureIsHalvedAndKeepsOnlyTheChannelsItNeeds) {
        constexpr uint32_t kSide = 600;
        Vector<uint8_t> greyNoise = Mixed(kSide, kSide, 1);
        Vector<uint8_t> opaque;
        Vector<uint8_t> seeThrough;
        for (const uint8_t value : greyNoise) {
            opaque.insert(opaque.end(), {value, value, value, uint8_t{255}});
            seeThrough.insert(seeThrough.end(), {value, value, value, uint8_t{100}});
        }
        Vector<ArtGenOrderPicture> pictures{PictureOf("small.png", 4, 4, 1, Mixed(4, 4, 1)), PictureOf("opaque.png", kSide, kSide, 4, opaque)};

        ASSERT_TRUE(Require(HalveLargestArtGenOrderPicture(pictures)));
        EXPECT_EQ(pictures[1].width, kSide / 2);
        EXPECT_EQ(ColourTypeOf(pictures[1].bytes), 0) << "grey";
        ASSERT_TRUE(Require(HalveLargestArtGenOrderPicture(pictures)));
        EXPECT_EQ(pictures[1].width, kSide / 4);
        EXPECT_FALSE(Require(HalveLargestArtGenOrderPicture(pictures))) << "no side is above the least one left";

        pictures = {PictureOf("alpha.png", kSide, 3, 4, Vector<uint8_t>(seeThrough.begin(), seeThrough.begin() + size_t{kSide} * 3 * 4))};
        ASSERT_TRUE(Require(HalveLargestArtGenOrderPicture(pictures)));
        EXPECT_EQ(pictures[0].height, 2u) << "an odd last row is kept";
        EXPECT_EQ(ColourTypeOf(pictures[0].bytes), 6) << "RGBA";
    }

    TEST(ArtGenOrderPicturesTest, APixelIsTheRoundedMeanOfItsBlock) {
        constexpr uint32_t kWidth = 300;
        Vector<uint8_t> pixels(size_t{kWidth} * 2, 0);
        pixels[0] = 10;
        pixels[1] = 11;
        pixels[kWidth] = 12;
        pixels[kWidth + 1] = 13;
        Vector<ArtGenOrderPicture> pictures{PictureOf("p.png", kWidth, 2, 1, pixels)};

        ASSERT_TRUE(Require(HalveLargestArtGenOrderPicture(pictures)));
        EXPECT_EQ(Require(DecodePngImage(pictures[0].bytes, kWidth)).pixels[0], 12);
    }

    TEST(ArtGenOrderPicturesTest, APngProvenLongerThanItsBudgetIsGivenUpAndOneThatFitsIsTheSame) {
        constexpr uint32_t kSide = 300;
        const Vector<uint8_t> pixels = Mixed(kSide, kSide, 3);
        const Vector<uint8_t> whole = EncodeArtGenOrderPng(kSide, kSide, 3, pixels);

        EXPECT_FALSE(EncodeArtGenOrderPngWithin(kSide, kSide, 3, pixels, whole.size() / 2).has_value());
        EXPECT_TRUE(Require(EncodeArtGenOrderPngWithin(kSide, kSide, 3, pixels, whole.size())) == whole);
    }

    TEST(ArtGenOrderPicturesTest, TheCacheHoldsItsNewestFiles) {
        ArtGenOrderPictureCache cache;
        const auto file = [](size_t n) { return ArtGenOrderPictureFile{Format("{}.png", n), 1, 1}; };
        for (size_t i = 0; i <= kMaxArtGenOrderCachedPictures; ++i) {
            cache.Add(file(i), 1, 1);
        }
        EXPECT_EQ(cache.Find(file(0)), nullptr);
        EXPECT_NE(cache.Find(file(kMaxArtGenOrderCachedPictures)), nullptr);
    }

}  // namespace BECore::Tests
