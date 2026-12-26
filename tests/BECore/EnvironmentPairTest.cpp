#include <BECore/Renderer/Environment/EnvironmentPair.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kWidth = 16;
        constexpr uint32_t kHeight = 8;
        constexpr uint32_t kLevels = 3;
        // Added to a texel's mark per level and per sky, so a texel says where it came from
        constexpr uint16_t kLevelMark = 1000;
        constexpr uint16_t kSkyMark = 10000;

        /// A sky whose every component holds its sky, its level and its place in the level
        EnvironmentData MakeSky(uint16_t sky, uint32_t width = kWidth, uint32_t levelCount = kLevels) {
            EnvironmentData data;
            data.width = width;
            data.height = width / 2;
            data.levelCount = levelCount;
            for (uint32_t level = 0; level < levelCount; ++level) {
                const size_t components = static_cast<size_t>(HdrImageLevelSide(data.width, level)) * HdrImageLevelSide(data.height, level) * kHdrImageComponents;
                for (size_t i = 0; i < components; ++i) {
                    data.texels.push_back(static_cast<uint16_t>(sky * kSkyMark + level * kLevelMark + i));
                }
            }
            return data;
        }

        void ExpectRefused(const EnvironmentData& first, const EnvironmentData& second, StringView why) {
            const std::expected<void, String> checked = CheckEnvironmentPair(first, second);
            ASSERT_FALSE(checked.has_value());
            EXPECT_NE(checked.error().find(String(why)), String::npos) << checked.error().c_str();
            EXPECT_NE(checked.error().find(String("cook both")), String::npos) << checked.error().c_str();
            EXPECT_FALSE(MakeEnvironmentPair(first, second).has_value());
        }

    }  // namespace

    TEST(EnvironmentPairTest, EveryLevelHoldsTheRowsOfTheFirstSkyAndThenThoseOfTheSecond) {
        const EnvironmentData first = MakeSky(1);
        const EnvironmentData second = MakeSky(2);

        const std::expected<EnvironmentPair, String> pair = MakeEnvironmentPair(first, second);

        ASSERT_TRUE(pair.has_value()) << pair.error().c_str();
        EXPECT_EQ(pair->width, kWidth);
        EXPECT_EQ(pair->height, 2 * kHeight);
        EXPECT_EQ(pair->levelCount, kLevels);
        ASSERT_TRUE(ValidateHdrImage(pair->AsHdrImage()).has_value());
        size_t at = 0;
        size_t from = 0;
        for (uint32_t level = 0; level < kLevels; ++level) {
            const size_t components = static_cast<size_t>(HdrImageLevelSide(kWidth, level)) * HdrImageLevelSide(kHeight, level) * kHdrImageComponents;
            EXPECT_EQ(HdrImageLevelSide(pair->height, level), 2 * HdrImageLevelSide(kHeight, level));
            for (const EnvironmentData* sky : {&first, &second}) {
                for (size_t i = 0; i < components; ++i) {
                    ASSERT_EQ(pair->texels[at + i], sky->texels[from + i]) << "level " << level << " component " << i;
                }
                at += components;
            }
            from += components;
        }
        EXPECT_EQ(at, pair->texels.size());
    }

    TEST(EnvironmentPairTest, SkiesOfDifferentSizesOrLevelCountsAreRefusedWithBothNamed) {
        ExpectRefused(MakeSky(1), MakeSky(2, 2 * kWidth), "16 x 8 with 3 levels and 32 x 16 with 3 levels");
        ExpectRefused(MakeSky(1), MakeSky(2, kWidth, kLevels - 1), "16 x 8 with 3 levels and 16 x 8 with 2 levels");
    }

    TEST(EnvironmentPairTest, AHeightThatALevelDoesNotHalveWithoutARestIsRefused) {
        // Level 2 of a height of 6 is 1 row, of a pair of 12 it would be 3
        ExpectRefused(MakeSky(1, 12), MakeSky(2, 12), "divisible by 4");
        EXPECT_TRUE(CheckEnvironmentPair(MakeSky(1, 12, 2), MakeSky(2, 12, 2)).has_value());
    }

    TEST(EnvironmentPairTest, ASkyThatIsNotOneIsRefused) {
        EnvironmentData damaged = MakeSky(2);
        damaged.texels.pop_back();
        EXPECT_FALSE(CheckEnvironmentPair(MakeSky(1), damaged).has_value());
        EXPECT_FALSE(CheckEnvironmentPair(EnvironmentData{}, MakeSky(2)).has_value());
    }

}  // namespace BECore::Tests
