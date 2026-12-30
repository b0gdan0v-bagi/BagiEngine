#include <BECore/Animation/Lerp.h>
#include <BECore/Math/Vec3.h>
#include <Common/MathScalarTypes.h>
#include <Common/MathTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    static_assert(Tweenable<Vec3>);
    static_assert(Vec3(1.0f, 2.0f, 3.0f) + Vec3(4.0f, 5.0f, 6.0f) == Vec3(5.0f, 7.0f, 9.0f));
    static_assert(Cross(Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f)) == Vec3(0.0f, 0.0f, 1.0f));

    TEST(Vec3Test, CompileTimeChecks) {}

    namespace {

        template <typename TMath>
        class Vec3Test : public ::testing::Test {
        protected:
            static constexpr typename TMath::Vec3Type kAxisX{1, 0, 0};
            static constexpr typename TMath::Vec3Type kAxisY{0, 1, 0};
            static constexpr typename TMath::Vec3Type kAxisZ{0, 0, 1};
        };

        TYPED_TEST_SUITE(Vec3Test, MathTypes, MathTypeNames);

        TYPED_TEST(Vec3Test, DefaultIsZero) {
            using Vec = typename TypeParam::Vec3Type;
            const Vec v;
            EXPECT_EQ(v, Vec(0, 0, 0));
        }

        TYPED_TEST(Vec3Test, Arithmetic) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec3Type;
            const Vec a{1, 2, 3};
            const Vec b{4, -5, 6};
            EXPECT_EQ(a + b, Vec(5, -3, 9));
            EXPECT_EQ(a - b, Vec(-3, 7, -3));
            EXPECT_EQ(-a, Vec(-1, -2, -3));
            EXPECT_EQ(a * Scalar{2}, Vec(2, 4, 6));
            EXPECT_EQ(Scalar{2} * a, Vec(2, 4, 6));
            EXPECT_EQ(b / Scalar{2}, Vec(2, -2.5, 3));
        }

        TYPED_TEST(Vec3Test, DotProduct) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec3Type;
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, Dot(Vec(1, 2, 3), Vec(4, -5, 6)), Scalar{12});
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, Dot(this->kAxisX, this->kAxisY), Scalar{0});
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, Dot(this->kAxisZ, this->kAxisZ), Scalar{1});
        }

        TYPED_TEST(Vec3Test, CrossProductIsRightHanded) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec3Type;
            EXPECT_EQ(Cross(this->kAxisX, this->kAxisY), this->kAxisZ);
            EXPECT_EQ(Cross(this->kAxisY, this->kAxisZ), this->kAxisX);
            EXPECT_EQ(Cross(this->kAxisZ, this->kAxisX), this->kAxisY);
            // Anti-commutative, and zero for parallel vectors
            EXPECT_EQ(Cross(this->kAxisY, this->kAxisX), -this->kAxisZ);
            EXPECT_EQ(Cross(this->kAxisX, this->kAxisX * Scalar{3}), Vec{});
            // Perpendicular to both operands
            const Vec a{1, 2, 3};
            const Vec b{-2, 0.5, 4};
            const Vec c = Cross(a, b);
            EXPECT_NEAR(Dot(c, a), Scalar{0}, TypeParam::kPerpendicularBound);
            EXPECT_NEAR(Dot(c, b), Scalar{0}, TypeParam::kPerpendicularBound);
        }

        TYPED_TEST(Vec3Test, Length) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec3Type;
            const Vec v{2, 3, 6};
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, v.LengthSquared(), Scalar{49});
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, v.Length(), Scalar{7});
        }

        TYPED_TEST(Vec3Test, NormalizedHasUnitLengthAndKeepsDirection) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec3Type;
            const Vec n = Vec(2, 3, 6).Normalized();
            if constexpr (std::is_same_v<Scalar, float>) {
                EXPECT_FLOAT_EQ(n.Length(), 1.0f);
            } else {
                EXPECT_NEAR(n.Length(), 1.0, TypeParam::kUnitLengthBound);
            }
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, n.x, Scalar{2} / Scalar{7});
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, n.y, Scalar{3} / Scalar{7});
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, n.z, Scalar{6} / Scalar{7});
        }

        TYPED_TEST(Vec3Test, NormalizedZeroStaysZero) {
            using Vec = typename TypeParam::Vec3Type;
            const Vec n = Vec{}.Normalized();
            EXPECT_EQ(n, Vec{});
            EXPECT_FALSE(std::isnan(n.x) || std::isnan(n.y) || std::isnan(n.z));
        }

        TYPED_TEST(Vec3Test, Lerp) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec3Type;
            const Vec from{0, 10, -4};
            const Vec to{4, -10, 4};
            EXPECT_EQ(Lerp(from, to, Scalar{0}), from);
            EXPECT_EQ(Lerp(from, to, Scalar{0.5}), Vec(2, 0, 0));
            EXPECT_EQ(Lerp(from, to, Scalar{1}), to);
            EXPECT_EQ(Lerp(from, to, Scalar{1.5}), Vec(6, -20, 8));
        }

        TYPED_TEST(Vec3Test, VisitPropertiesVisitsXYZInOrder) {
            using Scalar = typename TypeParam::Scalar;
            using Vec = typename TypeParam::Vec3Type;
            Vec v{1, 2, 3};
            StepVisitor<Scalar> visitor;
            EXPECT_TRUE(v.VisitProperties(visitor));
            ASSERT_EQ(visitor.names.size(), 3u);
            EXPECT_EQ(visitor.names[0], "x");
            EXPECT_EQ(visitor.names[1], "y");
            EXPECT_EQ(visitor.names[2], "z");
            EXPECT_EQ(v, Vec(2, 3, 4));
        }

    }  // namespace

    TEST(Vec3Test, IsFiniteSeesEveryComponent) {
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        EXPECT_TRUE(Vec3().IsFinite());
        EXPECT_FALSE(Vec3(kNaN, 0.0f, 0.0f).IsFinite());
        EXPECT_FALSE(Vec3(kInfinity, 0.0f, 0.0f).IsFinite());
        EXPECT_FALSE(Vec3(0.0f, kNaN, 0.0f).IsFinite());
        EXPECT_FALSE(Vec3(0.0f, kInfinity, 0.0f).IsFinite());
        EXPECT_FALSE(Vec3(0.0f, 0.0f, kNaN).IsFinite());
        EXPECT_FALSE(Vec3(0.0f, 0.0f, kInfinity).IsFinite());
    }

    TEST(Vec3Test, XmlRoundTrip) {
        const Vec3 original{1.5f, -2.25f, 1000.0f};
        const auto loaded = RoundTripThroughXml(original);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(*loaded, original);
    }

}  // namespace BECore::Tests
