#include <BECore/Math/Aabb.h>
#include <BECore/Renderer/TextureSampling.h>

namespace BECore::Tests {

    TEST(RenderHelpersTest, ABoxIsWithinADistanceOfItsNearestPoint) {
        const Aabb box{Vec3{-1.0f, -1.0f, -1.0f}, Vec3{1.0f, 1.0f, 1.0f}};

        EXPECT_TRUE(IsWithin(box, Vec3{0.5f, 0.0f, 0.0f}, 0.0f));
        EXPECT_TRUE(IsWithin(box, Vec3{3.0f, 0.0f, 0.0f}, 2.0f));
        EXPECT_FALSE(IsWithin(box, Vec3{3.5f, 0.0f, 0.0f}, 2.0f));
        EXPECT_FALSE(IsWithin(box, Vec3{3.0f, 3.0f, 0.0f}, 2.0f));
    }

    TEST(RenderHelpersTest, ListsOfWrapsThatDifferInOneModePackDifferently) {
        const TextureWrapping clamped{TextureWrap::Clamp, TextureWrap::Clamp};
        const TextureWrapping repeatedU{TextureWrap::Repeat, TextureWrap::Clamp};
        const TextureWrapping repeatedV{TextureWrap::Clamp, TextureWrap::Repeat};

        EXPECT_EQ(PackedWraps({clamped, repeatedU}), PackedWraps({clamped, repeatedU}));
        EXPECT_NE(PackedWraps({clamped, repeatedU}), PackedWraps({clamped, repeatedV}));
        EXPECT_NE(PackedWraps({clamped, repeatedU}), PackedWraps({repeatedU, clamped}));
        EXPECT_NE(PackedWraps({repeatedU, clamped}), PackedWraps({clamped, clamped}));
    }

}  // namespace BECore::Tests
