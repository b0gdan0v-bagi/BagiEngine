#include <BECore/Animation/Lerp.h>
#include <BECore/Math/Vec4d.h>
#include <Common/MathTestSupport.h>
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

    TEST(Vec4dTest, DefaultIsZero) {
        EXPECT_EQ(Vec4d{}, Vec4d(0.0, 0.0, 0.0, 0.0));
    }

    TEST(Vec4dTest, FromVec3dKeepsW) {
        const Vec4d point{Vec3d(1.0, 2.0, 3.0), 1.0};
        const Vec4d direction{Vec3d(1.0, 2.0, 3.0), 0.0};
        EXPECT_EQ(point.w, 1.0);
        EXPECT_EQ(direction.w, 0.0);
        EXPECT_EQ(point.XYZ(), Vec3d(1.0, 2.0, 3.0));
    }

    TEST(Vec4dTest, XyzDropsWWithoutDividing) {
        EXPECT_EQ(Vec4d(2.0, 4.0, 6.0, 2.0).XYZ(), Vec3d(2.0, 4.0, 6.0));
    }

    TEST(Vec4dTest, Arithmetic) {
        const Vec4d a{1.0, 2.0, 3.0, 4.0};
        const Vec4d b{4.0, -5.0, 6.0, 0.0};
        EXPECT_EQ(a + b, Vec4d(5.0, -3.0, 9.0, 4.0));
        EXPECT_EQ(a - b, Vec4d(-3.0, 7.0, -3.0, 4.0));
        EXPECT_EQ(-a, Vec4d(-1.0, -2.0, -3.0, -4.0));
        EXPECT_EQ(a * 2.0, Vec4d(2.0, 4.0, 6.0, 8.0));
        EXPECT_EQ(2.0 * a, Vec4d(2.0, 4.0, 6.0, 8.0));
        EXPECT_EQ(a / 2.0, Vec4d(0.5, 1.0, 1.5, 2.0));
    }

    TEST(Vec4dTest, DotAndLength) {
        const Vec4d a{1.0, 2.0, 3.0, 4.0};
        EXPECT_DOUBLE_EQ(Dot(a, Vec4d(2.0, 0.0, -1.0, 0.5)), 1.0);
        EXPECT_DOUBLE_EQ(a.LengthSquared(), 30.0);
        EXPECT_DOUBLE_EQ(Vec4d(2.0, 2.0, 2.0, 2.0).Length(), 4.0);
    }

    TEST(Vec4dTest, NormalizedHasUnitLength) {
        EXPECT_NEAR(Vec4d(1.0, 2.0, 3.0, 4.0).Normalized().Length(), 1.0, 1e-15);
    }

    TEST(Vec4dTest, NormalizedZeroStaysZero) {
        const Vec4d n = Vec4d{}.Normalized();
        EXPECT_EQ(n, Vec4d{});
        EXPECT_FALSE(std::isnan(n.x) || std::isnan(n.y) || std::isnan(n.z) || std::isnan(n.w));
    }

    TEST(Vec4dTest, Lerp) {
        const Vec4d from{0.0, 10.0, -4.0, 1.0};
        const Vec4d to{4.0, -10.0, 4.0, 3.0};
        EXPECT_EQ(Lerp(from, to, 0.0), from);
        EXPECT_EQ(Lerp(from, to, 0.5), Vec4d(2.0, 0.0, 0.0, 2.0));
        EXPECT_EQ(Lerp(from, to, 1.0), to);
    }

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

    TEST(Vec4dTest, VisitPropertiesVisitsXYZWInOrder) {
        Vec4d v{1.0, 2.0, 3.0, 4.0};
        StepVisitor<double> visitor;
        EXPECT_TRUE(v.VisitProperties(visitor));
        ASSERT_EQ(visitor.names.size(), 4u);
        EXPECT_EQ(visitor.names[0], "x");
        EXPECT_EQ(visitor.names[1], "y");
        EXPECT_EQ(visitor.names[2], "z");
        EXPECT_EQ(visitor.names[3], "w");
        EXPECT_EQ(v, Vec4d(2.0, 3.0, 4.0, 5.0));
    }

    TEST(Vec4dTest, XmlRoundTrip) {
        const Vec4d original{1.5, -2.25, 1000.0, 0.125};
        const auto loaded = RoundTripThroughXml(original);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(*loaded, original);
    }

}  // namespace BECore::Tests
