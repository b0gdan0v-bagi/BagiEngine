#include <BECore/Renderer/MipChain.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr Color kRed{255, 0, 0, 255};
        constexpr Color kBlack{0, 0, 0, 255};
        constexpr Color kWhite{255, 255, 255, 255};
        constexpr Color kNothing{0, 0, 0, 0};

        Vector<uint8_t> Pixels(std::initializer_list<Color> colors) {
            Vector<uint8_t> pixels;
            for (const Color& color : colors) {
                pixels.push_back(color.r);
                pixels.push_back(color.g);
                pixels.push_back(color.b);
                pixels.push_back(color.a);
            }
            return pixels;
        }

        Color Texel(const MipChain& chain, uint32_t level, uint32_t x, uint32_t y) {
            const Span<const uint8_t> pixels = chain.GetLevel(level);
            const size_t offset = (static_cast<size_t>(y) * chain.GetWidth(level) + x) * MipChain::kTexelBytes;
            return {pixels[offset], pixels[offset + 1], pixels[offset + 2], pixels[offset + 3]};
        }

        void ExpectColor(const Color& actual, const Color& expected) {
            EXPECT_EQ(actual.r, expected.r);
            EXPECT_EQ(actual.g, expected.g);
            EXPECT_EQ(actual.b, expected.b);
            EXPECT_EQ(actual.a, expected.a);
        }

        // A square of `side` units whose texture covers `texelsAcross` by `texelsDown` texels of a 64 x 64 picture
        float SquareTexelsPerPixel(float side, float texelsAcross, float texelsDown) {
            constexpr float kPicture = 64.0f;
            const GeometryVertex topLeft{0.0f, 0.0f, kWhite, 0.0f, 0.0f};
            const GeometryVertex topRight{side, 0.0f, kWhite, texelsAcross / kPicture, 0.0f};
            const GeometryVertex bottomLeft{0.0f, side, kWhite, 0.0f, texelsDown / kPicture};
            return MipChain::TexelsPerPixel(topLeft, topRight, bottomLeft, kPicture, kPicture);
        }

    }  // namespace

    TEST(MipChainTest, TheChainGoesDownToOneTexelWithinTheLimit) {
        EXPECT_EQ(MipChain::CountLevels(64, 64, TextureMips::Full()), 7u);
        EXPECT_EQ(MipChain::CountLevels(100, 37, TextureMips::Full()), 7u);
        EXPECT_EQ(MipChain::CountLevels(1, 8, TextureMips::Full()), 4u);
        EXPECT_EQ(MipChain::CountLevels(1, 1, TextureMips::Full()), 1u);
        EXPECT_EQ(MipChain::CountLevels(64, 64, TextureMips::None()), 1u);
        EXPECT_EQ(MipChain::CountLevels(64, 64, TextureMips::Limited(3)), 3u);
        EXPECT_EQ(MipChain::CountLevels(4, 4, TextureMips::Limited(20)), 3u);
        EXPECT_EQ(MipChain::CountLevels(4, 4, TextureMips::Limited(0)), 1u);
    }

    TEST(MipChainTest, TheSidesOfAnOddPictureHalveRoundedDownAndNeverVanish) {
        const Vector<uint8_t> pixels(5 * 3 * MipChain::kTexelBytes, 200);
        const MipChain chain(pixels.data(), 5, 3, TextureMips::Full());

        ASSERT_EQ(chain.GetLevelCount(), 3u);
        EXPECT_EQ(chain.GetWidth(1), 2u);
        EXPECT_EQ(chain.GetHeight(1), 1u);
        EXPECT_EQ(chain.GetWidth(2), 1u);
        EXPECT_EQ(chain.GetHeight(2), 1u);
        EXPECT_EQ(chain.GetLevel(1).size(), 2 * MipChain::kTexelBytes);
        EXPECT_EQ(chain.GetPixels().size(), 3 * MipChain::kTexelBytes);
        EXPECT_EQ(MipChain::ChainBytes(5, 3, 3), 18 * MipChain::kTexelBytes);
    }

    TEST(MipChainTest, ALineOfTexelsKeepsItsOtherSide) {
        const Vector<uint8_t> pixels = Pixels({kRed, kRed, kBlack, kBlack});
        const MipChain chain(pixels.data(), 1, 4, TextureMips::Full());

        ASSERT_EQ(chain.GetLevelCount(), 3u);
        EXPECT_EQ(chain.GetWidth(1), 1u);
        ExpectColor(Texel(chain, 1, 0, 0), kRed);
        ExpectColor(Texel(chain, 1, 0, 1), kBlack);
    }

    TEST(MipChainTest, ALevelLimitOfOneBuildsNothing) {
        const Vector<uint8_t> pixels = Pixels({kRed, kRed, kBlack, kBlack});
        const MipChain chain(pixels.data(), 2, 2, TextureMips::None());

        EXPECT_EQ(chain.GetLevelCount(), 1u);
        EXPECT_TRUE(chain.GetPixels().empty());
    }

    TEST(MipChainTest, ColourIsAveragedInLinearLight) {
        const Vector<uint8_t> pixels = Pixels({kBlack, kWhite, kWhite, kBlack});
        const MipChain chain(pixels.data(), 2, 2, TextureMips::Full());

        ASSERT_EQ(chain.GetLevelCount(), 2u);
        ExpectColor(Texel(chain, 1, 0, 0), {188, 188, 188, 255});
    }

    TEST(MipChainTest, AnOddSideDropsNoColumn) {
        const Vector<uint8_t> pixels = Pixels({kBlack, kBlack, kWhite});
        const MipChain chain(pixels.data(), 3, 1, TextureMips::Full());

        ASSERT_EQ(chain.GetLevelCount(), 2u);
        ExpectColor(Texel(chain, 1, 0, 0), {156, 156, 156, 255});
    }

    TEST(MipChainTest, ATransparentTexelGivesNoColourToItsNeighbour) {
        const Vector<uint8_t> pixels = Pixels({kRed, kNothing});
        const MipChain chain(pixels.data(), 2, 1, TextureMips::Full());

        ASSERT_EQ(chain.GetLevelCount(), 2u);
        ExpectColor(Texel(chain, 1, 0, 0), {255, 0, 0, 128});
    }

    TEST(MipChainTest, ATransparentTexelOfALevelTakesTheColourBesideIt) {
        const Vector<uint8_t> pixels = Pixels({kRed, kRed, kNothing, kNothing, kRed, kRed, kNothing, kNothing});
        const MipChain chain(pixels.data(), 4, 2, TextureMips::Full());

        ASSERT_EQ(chain.GetLevelCount(), 3u);
        ExpectColor(Texel(chain, 1, 0, 0), kRed);
        ExpectColor(Texel(chain, 1, 1, 0), {255, 0, 0, 0});
    }

    TEST(MipChainTest, AFlatColourComesBackExactlyAtEveryValue) {
        constexpr uint32_t kSide = 5;
        for (int value = 0; value < 256; ++value) {
            for (const uint8_t alpha : {uint8_t{255}, uint8_t{37}, uint8_t{0}}) {
                const Color color{static_cast<uint8_t>(value), static_cast<uint8_t>(255 - value), static_cast<uint8_t>(value ^ 0x55), alpha};
                Vector<uint8_t> pixels;
                for (uint32_t i = 0; i < kSide * kSide; ++i) {
                    pixels.insert(pixels.end(), {color.r, color.g, color.b, color.a});
                }
                const MipChain chain(pixels.data(), kSide, kSide, TextureMips::Full());
                for (uint32_t level = 1; level < chain.GetLevelCount(); ++level) {
                    ExpectColor(Texel(chain, level, 0, 0), color);
                }
                ASSERT_FALSE(HasFailure()) << "value " << value << ", alpha " << static_cast<int>(alpha);
            }
        }
    }

    TEST(MipChainTest, DataIsAveragedAsItsBytesWhateverTheAlpha) {
        // 4 x 2: the left block has no alpha at all, the right one differs from texel to texel
        const Vector<uint8_t> pixels = Pixels({{10, 20, 30, 0}, {10, 20, 30, 0}, {0, 100, 255, 0}, {255, 100, 0, 255}, {10, 20, 30, 0}, {10, 20, 30, 0}, {0, 100, 255, 0}, {255, 100, 0, 255}});
        const MipChain chain(pixels.data(), 4, 2, TextureMips::Limited(2), TexelContent::Data);

        // The left texel takes nothing from its neighbour, which colour would bleed into it
        ExpectColor(Texel(chain, 1, 0, 0), {10, 20, 30, 0});
        ExpectColor(Texel(chain, 1, 1, 0), {128, 100, 128, 128});
    }

    TEST(MipChainTest, APictureShownAtMoreThanHalfItsSizeStaysOnLevelZero) {
        EXPECT_EQ(MipChain::ChooseLevel(0.25f, 7), 0u);
        EXPECT_EQ(MipChain::ChooseLevel(1.0f, 7), 0u);
        EXPECT_EQ(MipChain::ChooseLevel(1.99f, 7), 0u);
        EXPECT_EQ(MipChain::ChooseLevel(2.0f, 7), 1u);
        EXPECT_EQ(MipChain::ChooseLevel(1.999999f, 7), 1u) << "a rounding error below half size";
        EXPECT_EQ(MipChain::ChooseLevel(7.9f, 7), 2u);
        EXPECT_EQ(MipChain::ChooseLevel(8.0f, 7), 3u);
        EXPECT_EQ(MipChain::ChooseLevel(1000.0f, 4), 3u);
        EXPECT_EQ(MipChain::ChooseLevel(8.0f, 1), 0u);
        EXPECT_EQ(MipChain::ChooseLevel(std::numeric_limits<float>::infinity(), 4), 3u);
        EXPECT_EQ(MipChain::ChooseLevel(std::numeric_limits<float>::quiet_NaN(), 4), 0u);
    }

    TEST(MipChainTest, ATriangleCountsTheAxisThatShrinksMost) {
        EXPECT_FLOAT_EQ(SquareTexelsPerPixel(8.0f, 64.0f, 64.0f), 8.0f);
        EXPECT_FLOAT_EQ(SquareTexelsPerPixel(64.0f, 64.0f, 64.0f), 1.0f);
        EXPECT_FLOAT_EQ(SquareTexelsPerPixel(8.0f, 8.0f, 64.0f), 8.0f) << "squashed in height only";
        EXPECT_FLOAT_EQ(SquareTexelsPerPixel(8.0f, -64.0f, 16.0f), 8.0f) << "mirrored";

        // Turned by a quarter: the u of the picture runs down the screen
        const GeometryVertex a{0.0f, 0.0f, kWhite, 0.0f, 0.0f};
        const GeometryVertex b{0.0f, 8.0f, kWhite, 1.0f, 0.0f};
        const GeometryVertex c{-32.0f, 0.0f, kWhite, 0.0f, 1.0f};
        EXPECT_FLOAT_EQ(MipChain::TexelsPerPixel(a, b, c, 64.0f, 64.0f), 8.0f);
    }

    TEST(MipChainTest, ATriangleWithoutAreaStaysOnLevelZero) {
        const GeometryVertex a{0.0f, 0.0f, kWhite, 0.0f, 0.0f};
        const GeometryVertex b{4.0f, 4.0f, kWhite, 1.0f, 0.0f};
        const GeometryVertex c{8.0f, 8.0f, kWhite, 0.0f, 1.0f};

        EXPECT_EQ(MipChain::TexelsPerPixel(a, b, c, 64.0f, 64.0f), 0.0f);
        EXPECT_EQ(MipChain::TexelsPerPixel(a, a, a, 64.0f, 64.0f), 0.0f);
    }

}  // namespace BECore::Tests
