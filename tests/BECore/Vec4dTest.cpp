#include <BECore/Animation/Lerp.h>
#include <BECore/Math/Vec4d.h>
#include <gtest/gtest.h>
#include <type_traits>

namespace BECore::Tests {

    static_assert(Tweenable<Vec4d>);
    static_assert(!std::is_convertible_v<Vec4, Vec4d> && !std::is_convertible_v<Vec4d, Vec4>);
    static_assert(std::is_constructible_v<Vec4d, Vec4>);
    static_assert(Vec4d(Vec3d(1.0, 2.0, 3.0), 4.0) == Vec4d(1.0, 2.0, 3.0, 4.0));
    static_assert(Vec4d(1.0, 2.0, 3.0, 4.0).XYZ() == Vec3d(1.0, 2.0, 3.0));

    namespace {

        /// A double that a float rounds away: the float spacing around 1 is about 1.2e-7
        constexpr double kBeyondFloat = 1.0 + 1e-12;

    }  // namespace

    TEST(Vec4dTest, CompileTimeChecks) {}

    TEST(Vec4dTest, WideningFromFloatIsExact) {
        const Vec4 f{0.1f, -3.5f, 1e20f, 0.125f};
        const Vec4d d{f};
        EXPECT_EQ(d.x, static_cast<double>(0.1f));
        EXPECT_EQ(d.y, -3.5);
        EXPECT_EQ(d.z, static_cast<double>(1e20f));
        EXPECT_EQ(d.w, 0.125);
        EXPECT_EQ(d.ToFloat(), f);
    }

    TEST(Vec4dTest, NarrowingRoundsToFloat) {
        const Vec4 f = Vec4d(0.1, kBeyondFloat, 16777217.0, -0.1).ToFloat();
        EXPECT_EQ(f.x, 0.1f);
        EXPECT_EQ(f.y, 1.0f);
        EXPECT_EQ(f.z, 16777216.0f);
        EXPECT_EQ(f.w, -0.1f);
    }

    TEST(Vec4dTest, KeepsWhatAFloatCannotHold) {
        const Vec4d v{kBeyondFloat, 0.0, 1e300, 0.0};
        EXPECT_NE(v.x, 1.0);
        EXPECT_EQ(v.x - 1.0, kBeyondFloat - 1.0);
        EXPECT_EQ((v * 1.0).z, 1e300);
    }

}  // namespace BECore::Tests
