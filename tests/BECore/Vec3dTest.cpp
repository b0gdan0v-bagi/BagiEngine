#include <BECore/Animation/Lerp.h>
#include <BECore/Math/Vec3d.h>
#include <gtest/gtest.h>
#include <type_traits>

namespace BECore::Tests {

    static_assert(Tweenable<Vec3d>);
    static_assert(!std::is_convertible_v<Vec3, Vec3d> && !std::is_convertible_v<Vec3d, Vec3>);
    static_assert(std::is_constructible_v<Vec3d, Vec3>);
    static_assert(Vec3d(1.0, 2.0, 3.0) + Vec3d(4.0, 5.0, 6.0) == Vec3d(5.0, 7.0, 9.0));
    static_assert(Cross(Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0)) == Vec3d(0.0, 0.0, 1.0));

    namespace {

        /// A double that a float rounds away: the float spacing around 1 is about 1.2e-7
        constexpr double kBeyondFloat = 1.0 + 1e-12;

    }  // namespace

    TEST(Vec3dTest, CompileTimeChecks) {}

    TEST(Vec3dTest, WideningFromFloatIsExact) {
        const Vec3 f{0.1f, -3.5f, 1e20f};
        const Vec3d d{f};
        EXPECT_EQ(d.x, static_cast<double>(0.1f));
        EXPECT_EQ(d.y, -3.5);
        EXPECT_EQ(d.z, static_cast<double>(1e20f));
        EXPECT_EQ(d.ToFloat(), f);
    }

    TEST(Vec3dTest, NarrowingRoundsToFloat) {
        const Vec3 f = Vec3d(0.1, kBeyondFloat, 16777217.0).ToFloat();
        EXPECT_EQ(f.x, 0.1f);
        EXPECT_EQ(f.y, 1.0f);
        EXPECT_EQ(f.z, 16777216.0f);
    }

    TEST(Vec3dTest, KeepsWhatAFloatCannotHold) {
        const Vec3d v{kBeyondFloat, 16777217.0, 1e300};
        EXPECT_NE(v.x, 1.0);
        EXPECT_EQ(v.x - 1.0, kBeyondFloat - 1.0);
        EXPECT_NE(v.y, static_cast<double>(v.ToFloat().y));
        EXPECT_EQ((v * 1.0).z, 1e300);
    }

    TEST(Vec3dTest, LengthKeepsPrecisionOfLargeOffsets) {
        const Vec3d a{1e8 + 0.25, 0.0, 0.0};
        const Vec3d b{1e8, 0.0, 0.0};
        EXPECT_EQ((a - b).Length(), 0.25);
    }

}  // namespace BECore::Tests
