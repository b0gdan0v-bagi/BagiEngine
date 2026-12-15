#include <BECore/Format/Format.h>
#include <BECore/Renderer/MipChain.h>
#include <Common/CookedPicture.h>
#include <CoreSDL/CookedTexture.h>
#include <TextureCook/TextureEncoder.h>
#include <algorithm>
#include <cstdlib>
#include <gtest/gtest.h>

namespace BECore::Tests {
    namespace {

        constexpr uint32_t kWidth = 64;
        constexpr uint32_t kHeight = 40;
        constexpr StringView kSource = "the bytes of the picture's file";
        /// The levels before this one have room for the features of MakeCookPicture(); in a smaller one a block holds too many colours
        constexpr uint32_t kSharpLevels = 3;

        Span<const uint8_t> BytesOf(StringView text) {
            return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
        }

        struct Cooked {
            RgbaImage image;
            MipChain chain;
            Vector<uint8_t> file;
        };

        Cooked Cook(uint32_t width, uint32_t height, TextureMips mips = TextureMips::Full()) {
            RgbaImage image = MakeCookPicture(width, height);
            MipChain chain(image.pixels.data(), width, height, mips);
            auto file = EncodeCookedTexture(image, chain, CookedSourceKey(BytesOf(kSource), mips));
            EXPECT_TRUE(file.has_value()) << file.error().c_str();
            return {std::move(image), std::move(chain), file ? std::move(*file) : Vector<uint8_t>{}};
        }

        struct Difference {
            int32_t largest = 0;
            double mean = 0.0;
        };

        Difference Compare(Span<const uint8_t> read, Span<const uint8_t> source) {
            Difference difference;
            EXPECT_EQ(read.size(), source.size());
            const size_t size = std::min(read.size(), source.size());
            for (size_t i = 0; i < size; ++i) {
                const int32_t distance = std::abs(static_cast<int32_t>(read[i]) - source[i]);
                difference.largest = std::max(difference.largest, distance);
                difference.mean += distance;
            }
            difference.mean /= static_cast<double>(std::max<size_t>(size, 1));
            return difference;
        }

        bool Refuses(Vector<uint8_t> file) {
            return !CookedTexture::Open(std::move(file)).has_value();
        }

    }  // namespace

    TEST(CookedTextureTest, EveryLevelReadsBackNearItsSource) {
        const Cooked cooked = Cook(kWidth, kHeight);
        const auto texture = CookedTexture::Open(cooked.file);
        ASSERT_TRUE(texture.has_value()) << texture.error().c_str();
        EXPECT_EQ(texture->GetWidth(), kWidth);
        EXPECT_EQ(texture->GetHeight(), kHeight);

        const auto read = texture->ReadRgba(TextureMips::Full());
        ASSERT_TRUE(read.has_value()) << read.error().c_str();
        ASSERT_EQ(read->levelCount, cooked.chain.GetLevelCount());
        EXPECT_TRUE(read->image.hasAlpha);

        size_t at = 0;
        for (uint32_t level = 0; level < read->levelCount; ++level) {
            Span<const uint8_t> source{cooked.image.pixels.data(), cooked.image.pixels.size()};
            Span<const uint8_t> pixels{read->image.pixels.data(), read->image.pixels.size()};
            if (level > 0) {
                source = cooked.chain.GetLevel(level);
                pixels = Span<const uint8_t>{read->mipPixels.data(), read->mipPixels.size()}.subspan(at, source.size());
                at += source.size();
            }
            const Difference difference = Compare(pixels, source);
            // A wrong level, order of channels or colour space is far past either bound
            EXPECT_LE(difference.mean, level < kSharpLevels ? 4.0 : 24.0) << "level " << level;
            EXPECT_LE(difference.largest, level < kSharpLevels ? 40 : 128) << "level " << level;
        }
        EXPECT_EQ(at, read->mipPixels.size());
    }

    TEST(CookedTextureTest, BlocksOfEveryFormatCoverEveryLevel) {
        const Cooked cooked = Cook(kWidth, kHeight);
        const auto texture = CookedTexture::Open(cooked.file);
        ASSERT_TRUE(texture.has_value()) << texture.error().c_str();

        Vector<Vector<uint8_t>> byFormat;
        for (const auto format : EnumUtils<TextureBlockFormat>::Values()) {
            const auto blocks = texture->ReadBlocks(format, TextureMips::Full());
            ASSERT_TRUE(blocks.has_value()) << blocks.error().c_str();
            EXPECT_EQ(blocks->format, format);
            ASSERT_EQ(blocks->levelCount, cooked.chain.GetLevelCount());
            // 16 x 10 blocks, then 8 x 5, 4 x 3 (10 texels high), 2 x 2 (5), and one for each of the last three levels
            EXPECT_EQ(blocks->GetLevel(0).size(), 16u * 10 * 16);
            EXPECT_EQ(blocks->GetLevel(2).size(), 4u * 3 * 16);
            EXPECT_EQ(blocks->GetLevel(blocks->levelCount - 1).size(), 16u);
            EXPECT_EQ(blocks->blocks.size(), (16u * 10 + 8 * 5 + 4 * 3 + 2 * 2 + 3) * 16);
            byFormat.push_back(blocks->blocks);
        }
        ASSERT_EQ(byFormat.size(), 3u);
        EXPECT_NE(byFormat[0], byFormat[1]);
        EXPECT_NE(byFormat[0], byFormat[2]);
        EXPECT_NE(byFormat[1], byFormat[2]);
    }

    TEST(CookedTextureTest, ReadsNoMoreLevelsThanAskedOrThanTheFileHas) {
        const auto limited = CookedTexture::Open(Cook(kWidth, kHeight, TextureMips::Limited(3)).file);
        ASSERT_TRUE(limited.has_value()) << limited.error().c_str();
        EXPECT_EQ(limited->GetLevelCount(), 3u);

        const auto asked = limited->ReadBlocks(TextureBlockFormat::Bc7, TextureMips::Limited(2));
        ASSERT_TRUE(asked.has_value()) << asked.error().c_str();
        EXPECT_EQ(asked->levelCount, 2u);

        const auto all = limited->ReadRgba(TextureMips::Full());
        ASSERT_TRUE(all.has_value()) << all.error().c_str();
        EXPECT_EQ(all->levelCount, 3u);

        const auto none = limited->ReadRgba(TextureMips::None());
        ASSERT_TRUE(none.has_value()) << none.error().c_str();
        EXPECT_EQ(none->levelCount, 1u);
        EXPECT_TRUE(none->mipPixels.empty());
    }

    TEST(CookedTextureTest, AChangedSourceOrMipLimitHasAnotherKey) {
        const auto texture = CookedTexture::Open(Cook(kWidth, kHeight).file);
        ASSERT_TRUE(texture.has_value()) << texture.error().c_str();

        EXPECT_EQ(texture->GetSourceKey(), StringView{CookedSourceKey(BytesOf(kSource), TextureMips::Full())});
        EXPECT_NE(texture->GetSourceKey(), StringView{CookedSourceKey(BytesOf("the bytes of the picture's fill"), TextureMips::Full())});
        EXPECT_NE(texture->GetSourceKey(), StringView{CookedSourceKey(BytesOf(kSource), TextureMips::None())});
    }

    TEST(CookedTextureTest, ADamagedOrForeignFileIsRefused) {
        const Vector<uint8_t> file = Cook(kWidth, kHeight).file;
        ASSERT_FALSE(Refuses(file));

        EXPECT_TRUE(Refuses({}));
        EXPECT_TRUE(Refuses(Vector<uint8_t>(4096, 7)));
        for (const size_t length : {size_t{12}, size_t{80}, file.size() / 2, file.size() - 1}) {
            EXPECT_TRUE(Refuses(Vector<uint8_t>(file.begin(), file.begin() + static_cast<ptrdiff_t>(length)))) << "cut to " << length;
        }
        // Every part of the file, the header, the keys and the levels
        for (size_t at = 0; at < file.size(); at += 37) {
            Vector<uint8_t> flipped = file;
            flipped[at] ^= 0x10;
            EXPECT_TRUE(Refuses(std::move(flipped))) << "byte " << at;
        }

        // A KTX2 file of someone else has no key of the engine
        Vector<uint8_t> foreign = file;
        const StringView name = kCookedDigestKeyName;
        const auto found = std::search(foreign.begin(), foreign.end(), name.begin(), name.end());
        ASSERT_NE(found, foreign.end());
        *found = 'x';
        EXPECT_TRUE(Refuses(std::move(foreign)));
    }

    TEST(CookedTextureTest, TheCookedFileStandsBesideItsPicture) {
        EXPECT_EQ(CookedTexturePath("assets/ui/hero.png"), "assets/ui/hero.png.ktx2");
    }

}  // namespace BECore::Tests
