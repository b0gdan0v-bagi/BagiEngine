#include <BECore/Animation/Lerp.h>
#include <BECore/Math/Vec2d.h>
#include <Common/MathTestSupport.h>
#include <gtest/gtest.h>
#include <limits>
#include <type_traits>

namespace BECore::Tests {

    static_assert(Tweenable<Vec2d>);
    static_assert(!std::is_convertible_v<Vec2, Vec2d> && !std::is_convertible_v<Vec2d, Vec2>);
    static_assert(std::is_constructible_v<Vec2d, Vec2>);
    static_assert(Vec2d(1.0, 2.0) + Vec2d(3.0, 4.0) == Vec2d(4.0, 6.0));

    namespace {

        /// A double that a float rounds away: the float spacing around 1 is about 1.2e-7
        constexpr double kBeyondFloat = 1.0 + 1e-12;

    }  // namespace

    TEST(Vec2dTest, CompileTimeChecks) {}

    TEST(Vec2dTest, DefaultIsZero) {
        EXPECT_EQ(Vec2d{}, Vec2d(0.0, 0.0));
    }

    TEST(Vec2dTest, Arithmetic) {
        const Vec2d a{1.0, 2.0};
        const Vec2d b{4.0, -5.0};
        EXPECT_EQ(a + b, Vec2d(5.0, -3.0));
        EXPECT_EQ(a - b, Vec2d(-3.0, 7.0));
        EXPECT_EQ(a * 2.0, Vec2d(2.0, 4.0));
    }

    TEST(Vec2dTest, IsFiniteRejectsNanAndInfinity) {
        EXPECT_TRUE(Vec2d(1.0, 2.0).IsFinite());
        EXPECT_FALSE(Vec2d(std::numeric_limits<double>::quiet_NaN(), 0.0).IsFinite());
        EXPECT_FALSE(Vec2d(0.0, std::numeric_limits<double>::infinity()).IsFinite());
    }

    TEST(Vec2dTest, Lerp) {
        const Vec2d from{0.0, 10.0};
        const Vec2d to{4.0, -10.0};
        EXPECT_EQ(Lerp(from, to, 0.0), from);
        EXPECT_EQ(Lerp(from, to, 0.5), Vec2d(2.0, 0.0));
        EXPECT_EQ(Lerp(from, to, 1.0), to);
        EXPECT_EQ(Lerp(from, to, 1.5), Vec2d(6.0, -20.0));
    }

    TEST(Vec2dTest, WideningFromFloatIsExact) {
        const Vec2 f{0.1f, -3.5f};
        const Vec2d d{f};
        EXPECT_EQ(d.x, static_cast<double>(0.1f));
        EXPECT_EQ(d.y, -3.5);
        EXPECT_EQ(d.ToFloat(), f);
    }

    TEST(Vec2dTest, NarrowingRoundsToFloat) {
        const Vec2 f = Vec2d(0.1, kBeyondFloat).ToFloat();
        EXPECT_EQ(f.x, 0.1f);
        EXPECT_EQ(f.y, 1.0f);
    }

    TEST(Vec2dTest, KeepsWhatAFloatCannotHold) {
        const Vec2d v = Vec2d(kBeyondFloat, 1e300) + Vec2d(0.0, 0.0);
        EXPECT_NE(v.x, 1.0);
        EXPECT_EQ(v.x - 1.0, kBeyondFloat - 1.0);
        EXPECT_EQ(v.y, 1e300);
    }

    TEST(Vec2dTest, VisitPropertiesVisitsXYInOrder) {
        Vec2d v{1.0, 2.0};
        StepVisitor<double> visitor;
        EXPECT_TRUE(v.VisitProperties(visitor));
        ASSERT_EQ(visitor.names.size(), 2u);
        EXPECT_EQ(visitor.names[0], "x");
        EXPECT_EQ(visitor.names[1], "y");
        EXPECT_EQ(v, Vec2d(2.0, 3.0));
    }

    TEST(Vec2dTest, XmlRoundTrip) {
        const Vec2d original{1.5, -2.25};
        const auto loaded = RoundTripThroughXml(original);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(*loaded, original);
    }

}  // namespace BECore::Tests
