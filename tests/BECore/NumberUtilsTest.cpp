#include <BECore/Math/NumberUtils.h>
#include <gtest/gtest.h>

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

}  // namespace BECore::Tests
