#include <BECore/Animation/Lerp.h>
#include <BECore/Math/Vec3d.h>
#include <Common/MathTestSupport.h>
#include <gtest/gtest.h>
#include <type_traits>

namespace BECore::Tests {

    static_assert(Tweenable<Vec3d>);
    static_assert(!std::is_convertible_v<Vec3, Vec3d> && !std::is_convertible_v<Vec3d, Vec3>);
    static_assert(std::is_constructible_v<Vec3d, Vec3>);
    static_assert(Vec3d(1.0, 2.0, 3.0) + Vec3d(4.0, 5.0, 6.0) == Vec3d(5.0, 7.0, 9.0));
    static_assert(Cross(Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0)) == Vec3d(0.0, 0.0, 1.0));

    namespace {

        constexpr Vec3d kAxisX{1.0, 0.0, 0.0};
        constexpr Vec3d kAxisY{0.0, 1.0, 0.0};
        constexpr Vec3d kAxisZ{0.0, 0.0, 1.0};

        /// A double that a float rounds away: the float spacing around 1 is about 1.2e-7
        constexpr double kBeyondFloat = 1.0 + 1e-12;

    }  // namespace

    TEST(Vec3dTest, CompileTimeChecks) {}

    TEST(Vec3dTest, DefaultIsZero) {
        EXPECT_EQ(Vec3d{}, Vec3d(0.0, 0.0, 0.0));
    }

    TEST(Vec3dTest, Arithmetic) {
        const Vec3d a{1.0, 2.0, 3.0};
        const Vec3d b{4.0, -5.0, 6.0};
        EXPECT_EQ(a + b, Vec3d(5.0, -3.0, 9.0));
        EXPECT_EQ(a - b, Vec3d(-3.0, 7.0, -3.0));
        EXPECT_EQ(-a, Vec3d(-1.0, -2.0, -3.0));
        EXPECT_EQ(a * 2.0, Vec3d(2.0, 4.0, 6.0));
        EXPECT_EQ(2.0 * a, Vec3d(2.0, 4.0, 6.0));
        EXPECT_EQ(b / 2.0, Vec3d(2.0, -2.5, 3.0));
    }

    TEST(Vec3dTest, DotProduct) {
        EXPECT_DOUBLE_EQ(Dot(Vec3d(1.0, 2.0, 3.0), Vec3d(4.0, -5.0, 6.0)), 12.0);
        EXPECT_DOUBLE_EQ(Dot(kAxisX, kAxisY), 0.0);
        EXPECT_DOUBLE_EQ(Dot(kAxisZ, kAxisZ), 1.0);
    }

    TEST(Vec3dTest, CrossProductIsRightHanded) {
        EXPECT_EQ(Cross(kAxisX, kAxisY), kAxisZ);
        EXPECT_EQ(Cross(kAxisY, kAxisZ), kAxisX);
        EXPECT_EQ(Cross(kAxisZ, kAxisX), kAxisY);
        EXPECT_EQ(Cross(kAxisY, kAxisX), -kAxisZ);
        EXPECT_EQ(Cross(kAxisX, kAxisX * 3.0), Vec3d{});
        const Vec3d a{1.0, 2.0, 3.0};
        const Vec3d b{-2.0, 0.5, 4.0};
        const Vec3d c = Cross(a, b);
        EXPECT_NEAR(Dot(c, a), 0.0, 1e-14);
        EXPECT_NEAR(Dot(c, b), 0.0, 1e-14);
    }

    TEST(Vec3dTest, Length) {
        const Vec3d v{2.0, 3.0, 6.0};
        EXPECT_DOUBLE_EQ(v.LengthSquared(), 49.0);
        EXPECT_DOUBLE_EQ(v.Length(), 7.0);
    }

    TEST(Vec3dTest, NormalizedHasUnitLengthAndKeepsDirection) {
        const Vec3d n = Vec3d(2.0, 3.0, 6.0).Normalized();
        EXPECT_NEAR(n.Length(), 1.0, 1e-15);
        EXPECT_DOUBLE_EQ(n.x, 2.0 / 7.0);
        EXPECT_DOUBLE_EQ(n.y, 3.0 / 7.0);
        EXPECT_DOUBLE_EQ(n.z, 6.0 / 7.0);
    }

    TEST(Vec3dTest, NormalizedZeroStaysZero) {
        const Vec3d n = Vec3d{}.Normalized();
        EXPECT_EQ(n, Vec3d{});
        EXPECT_FALSE(std::isnan(n.x) || std::isnan(n.y) || std::isnan(n.z));
    }

    TEST(Vec3dTest, Lerp) {
        const Vec3d from{0.0, 10.0, -4.0};
        const Vec3d to{4.0, -10.0, 4.0};
        EXPECT_EQ(Lerp(from, to, 0.0), from);
        EXPECT_EQ(Lerp(from, to, 0.5), Vec3d(2.0, 0.0, 0.0));
        EXPECT_EQ(Lerp(from, to, 1.0), to);
        EXPECT_EQ(Lerp(from, to, 1.5), Vec3d(6.0, -20.0, 8.0));
    }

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

    TEST(Vec3dTest, VisitPropertiesVisitsXYZInOrder) {
        Vec3d v{1.0, 2.0, 3.0};
        StepVisitor<double> visitor;
        EXPECT_TRUE(v.VisitProperties(visitor));
        ASSERT_EQ(visitor.names.size(), 3u);
        EXPECT_EQ(visitor.names[0], "x");
        EXPECT_EQ(visitor.names[1], "y");
        EXPECT_EQ(visitor.names[2], "z");
        EXPECT_EQ(v, Vec3d(2.0, 3.0, 4.0));
    }

    TEST(Vec3dTest, XmlRoundTrip) {
        const Vec3d original{1.5, -2.25, 1000.0};
        const auto loaded = RoundTripThroughXml(original);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(*loaded, original);
    }

}  // namespace BECore::Tests
