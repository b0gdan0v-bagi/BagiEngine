#include <BECore/Animation/Lerp.h>
#include <BECore/Math/Vec4.h>
#include <Common/MathScalarTypes.h>
#include <Common/MathTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    static_assert(Tweenable<Vec4>);
    static_assert(Vec4(Vec3(1.0f, 2.0f, 3.0f), 4.0f) == Vec4(1.0f, 2.0f, 3.0f, 4.0f));
    static_assert(Vec4(1.0f, 2.0f, 3.0f, 4.0f).XYZ() == Vec3(1.0f, 2.0f, 3.0f));

    TEST(Vec4Test, CompileTimeChecks) {}

    namespace {

        template <typename TMath>
        class Vec4Test : public ::testing::Test {};

        TYPED_TEST_SUITE(Vec4Test, MathTypes, MathTypeNames);

        TYPED_TEST(Vec4Test, DefaultIsZero) {
            using Vec = typename TypeParam::Vec4Type;
            const Vec v;
            EXPECT_EQ(v, Vec(0, 0, 0, 0));
        }

        TYPED_TEST(Vec4Test, FromVec3KeepsW) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec4Type;
            using Vec3Type = typename TypeParam::Vec3Type;
            const Vec point{Vec3Type(1, 2, 3), 1};
            const Vec direction{Vec3Type(1, 2, 3), 0};
            EXPECT_EQ(point.w, Scalar{1});
            EXPECT_EQ(direction.w, Scalar{0});
            EXPECT_EQ(point.XYZ(), Vec3Type(1, 2, 3));
        }

        TYPED_TEST(Vec4Test, XyzDropsWWithoutDividing) {
            using Vec = typename TypeParam::Vec4Type;
            using Vec3Type = typename TypeParam::Vec3Type;
            EXPECT_EQ(Vec(2, 4, 6, 2).XYZ(), Vec3Type(2, 4, 6));
        }

        TYPED_TEST(Vec4Test, Arithmetic) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec4Type;
            const Vec a{1, 2, 3, 4};
            const Vec b{4, -5, 6, 0};
            EXPECT_EQ(a + b, Vec(5, -3, 9, 4));
            EXPECT_EQ(a - b, Vec(-3, 7, -3, 4));
            EXPECT_EQ(-a, Vec(-1, -2, -3, -4));
            EXPECT_EQ(a * Scalar{2}, Vec(2, 4, 6, 8));
            EXPECT_EQ(Scalar{2} * a, Vec(2, 4, 6, 8));
            EXPECT_EQ(a / Scalar{2}, Vec(0.5, 1, 1.5, 2));
        }

        TYPED_TEST(Vec4Test, DotAndLength) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec4Type;
            const Vec a{1, 2, 3, 4};
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, Dot(a, Vec(2, 0, -1, 0.5)), Scalar{1});
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, a.LengthSquared(), Scalar{30});
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, Vec(2, 2, 2, 2).Length(), Scalar{4});
        }

        TYPED_TEST(Vec4Test, NormalizedHasUnitLength) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec4Type;
            const Scalar length = Vec(1, 2, 3, 4).Normalized().Length();
            if constexpr (std::is_same_v<Scalar, float>) {
                EXPECT_FLOAT_EQ(length, 1.0f);
            } else {
                EXPECT_NEAR(length, 1.0, TypeParam::kUnitLengthBound);
            }
        }

        TYPED_TEST(Vec4Test, NormalizedZeroStaysZero) {
            using Vec = typename TypeParam::Vec4Type;
            const Vec n = Vec{}.Normalized();
            EXPECT_EQ(n, Vec{});
            EXPECT_FALSE(std::isnan(n.x) || std::isnan(n.y) || std::isnan(n.z) || std::isnan(n.w));
        }

        TYPED_TEST(Vec4Test, Lerp) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec4Type;
            const Vec from{0, 10, -4, 1};
            const Vec to{4, -10, 4, 3};
            EXPECT_EQ(Lerp(from, to, Scalar{0}), from);
            EXPECT_EQ(Lerp(from, to, Scalar{0.5}), Vec(2, 0, 0, 2));
            EXPECT_EQ(Lerp(from, to, Scalar{1}), to);
        }

        TYPED_TEST(Vec4Test, VisitPropertiesVisitsXYZWInOrder) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec4Type;
            Vec v{1, 2, 3, 4};
            StepVisitor<Scalar> visitor;
            EXPECT_TRUE(v.VisitProperties(visitor));
            ASSERT_EQ(visitor.names.size(), 4u);
            EXPECT_EQ(visitor.names[0], "x");
            EXPECT_EQ(visitor.names[1], "y");
            EXPECT_EQ(visitor.names[2], "z");
            EXPECT_EQ(visitor.names[3], "w");
            EXPECT_EQ(v, Vec(2, 3, 4, 5));
        }

    }  // namespace

    TEST(Vec4Test, IsFiniteSeesEveryComponent) {
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        EXPECT_TRUE(Vec4().IsFinite());
        EXPECT_FALSE(Vec4(kNaN, 0.0f, 0.0f, 0.0f).IsFinite());
        EXPECT_FALSE(Vec4(kInfinity, 0.0f, 0.0f, 0.0f).IsFinite());
        EXPECT_FALSE(Vec4(0.0f, kNaN, 0.0f, 0.0f).IsFinite());
        EXPECT_FALSE(Vec4(0.0f, kInfinity, 0.0f, 0.0f).IsFinite());
        EXPECT_FALSE(Vec4(0.0f, 0.0f, kNaN, 0.0f).IsFinite());
        EXPECT_FALSE(Vec4(0.0f, 0.0f, kInfinity, 0.0f).IsFinite());
        EXPECT_FALSE(Vec4(0.0f, 0.0f, 0.0f, kNaN).IsFinite());
        EXPECT_FALSE(Vec4(0.0f, 0.0f, 0.0f, kInfinity).IsFinite());
    }

    TEST(Vec4Test, XmlRoundTrip) {
        const Vec4 original{1.5f, -2.25f, 1000.0f, 0.125f};
        const auto loaded = RoundTripThroughXml(original);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(*loaded, original);
    }

}  // namespace BECore::Tests
