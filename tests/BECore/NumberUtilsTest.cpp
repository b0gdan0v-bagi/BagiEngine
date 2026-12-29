#include <BECore/Math/NumberUtils.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    static_assert(AlignUp(0u, 16u) == 0u);
    static_assert(AlignUp(1u, 16u) == 16u);
    static_assert(AlignUp(16u, 16u) == 16u);
    static_assert(AlignUp(17u, 16u) == 32u);
    static_assert(AlignUp(7u, 1u) == 7u);
    // A type narrower than int: the mask must not keep the bits of the promotion
    static_assert(AlignUp(uint8_t{9}, uint8_t{8}) == uint8_t{16});
    static_assert(AlignUp(uint64_t{0x1'0000'0001}, uint64_t{8}) == uint64_t{0x1'0000'0008});

    TEST(NumberUtilsTest, AlignUpAtRunTime) {
        for (size_t value = 0; value <= 64; ++value) {
            const size_t aligned = AlignUp(value, size_t{8});
            EXPECT_EQ(aligned % 8, 0u);
            EXPECT_GE(aligned, value);
            EXPECT_LT(aligned - value, 8u);
        }
    }

    TEST(NumberUtilsTest, ANumberThatIsNotFiniteTakesTheFallback) {
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        for (const float value : {std::numeric_limits<float>::quiet_NaN(), kInfinity, -kInfinity}) {
            // The fallback is outside the range: it is given as it is
            EXPECT_EQ(ClampFinite(value, 0.0f, 1.0f, 5.0f), 5.0f);
            EXPECT_EQ(FiniteOr(value, 5.0f), 5.0f);
            EXPECT_FALSE(IsFiniteAndNotNegative(value));
            EXPECT_FALSE(IsFiniteAndPositive(value));
            EXPECT_EQ(FiniteOrZero(value), 0.0f);
        }
    }

    TEST(NumberUtilsTest, AFiniteNumberIsKeptWithinTheBounds) {
        EXPECT_EQ(ClampFinite(0.0f, 0.0f, 1.0f, 5.0f), 0.0f);
        EXPECT_EQ(ClampFinite(1.0f, 0.0f, 1.0f, 5.0f), 1.0f);
        EXPECT_EQ(ClampFinite(-2.0f, 0.0f, 1.0f, 5.0f), 0.0f);
        EXPECT_EQ(ClampFinite(2.0f, 0.0f, 1.0f, 5.0f), 1.0f);
        EXPECT_EQ(FiniteOr(-2.0f, 5.0f), -2.0f);
        EXPECT_TRUE(IsFiniteAndNotNegative(0.0f));
        EXPECT_FALSE(IsFiniteAndNotNegative(-2.0f));
        EXPECT_TRUE(IsFiniteAndPositive(2.0f));
        EXPECT_FALSE(IsFiniteAndPositive(0.0f));
        EXPECT_FALSE(IsFiniteAndPositive(-2.0f));
        EXPECT_EQ(FiniteOrZero(-2.0f), -2.0f);
    }

}  // namespace BECore::Tests
