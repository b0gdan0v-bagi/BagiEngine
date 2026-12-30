#include <BECore/Math/Mat4.h>
#include <BECore/Math/Mat4d.h>
#include <Common/MathTestSupport.h>
#include <gtest/gtest.h>
#include <type_traits>

namespace BECore::Tests {

    static_assert(!std::is_convertible_v<Mat4, Mat4d> && !std::is_convertible_v<Mat4d, Mat4>);
    static_assert(std::is_constructible_v<Mat4d, Mat4>);
    static_assert(Mat4d{} == Mat4d::Identity());
    static_assert(Mat4d::Translation(Vec3d(1.0, 2.0, 3.0)).TransformPoint(Vec3d(1.0, 1.0, 1.0)) == Vec3d(2.0, 3.0, 4.0));
    static_assert(Mat4d::Translation(Vec3d(1.0, 2.0, 3.0)).TransformDirection(Vec3d(1.0, 1.0, 1.0)) == Vec3d(1.0, 1.0, 1.0));

    namespace {

        constexpr Vec3d kAxisY{0.0, 1.0, 0.0};

    }  // namespace

    TEST(Mat4dTest, CompileTimeChecks) {}

    TEST(Mat4dTest, WideningFromFloatIsExactAndNarrowingGivesItBack) {
        const Mat4 f = Mat4::Translation(Vec3(0.1f, -3.5f, 1e20f)) * Mat4::Scale(Vec3(2.0f, 0.3f, 7.0f));
        const Mat4d d{f};
        for (size_t i = 0; i < Mat4d::kElementCount; ++i) {
            EXPECT_EQ(d.Data()[i], static_cast<double>(f.Data()[i])) << i;
        }
        EXPECT_EQ(d.ToFloat(), f);
    }

    TEST(Mat4dTest, NarrowingRounds) {
        const Mat4 f = Mat4d::Translation(Vec3d(1.0 + 1e-12, 16777217.0, 0.1)).ToFloat();
        EXPECT_EQ(f(0, 3), 1.0f);
        EXPECT_EQ(f(1, 3), 16777216.0f);
        EXPECT_EQ(f(2, 3), 0.1f);
    }

    TEST(Mat4dTest, AgreesWithTheFloatMatrixToFloatPrecision) {
        const Mat4d d = Mat4d::Translation(Vec3d(3.0, -2.0, 5.0)) * Mat4d::RotationY(0.7) * Mat4d::RotationX(-0.4) * Mat4d::Scale(Vec3d(2.0, 0.5, 3.0));
        const Mat4 f = Mat4::Translation(Vec3(3.0f, -2.0f, 5.0f)) * Mat4::RotationY(0.7f) * Mat4::RotationX(-0.4f) * Mat4::Scale(Vec3(2.0f, 0.5f, 3.0f));
        for (size_t row = 0; row < Mat4d::kDimension; ++row) {
            for (size_t column = 0; column < Mat4d::kDimension; ++column) {
                EXPECT_NEAR(d(row, column), static_cast<double>(f(row, column)), 1e-5) << row << "," << column;
            }
        }
        const Mat4d view = Mat4d::LookAt(Vec3d(3.0, 4.0, 5.0), Vec3d(1.0, 2.0, 0.0), kAxisY);
        const Mat4 viewF = Mat4::LookAt(Vec3(3.0f, 4.0f, 5.0f), Vec3(1.0f, 2.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
        const Mat4d projection = Mat4d::Perspective(1.0, 16.0 / 9.0, 0.1, 100.0);
        const Mat4 projectionF = Mat4::Perspective(1.0f, 16.0f / 9.0f, 0.1f, 100.0f);
        for (size_t row = 0; row < Mat4d::kDimension; ++row) {
            for (size_t column = 0; column < Mat4d::kDimension; ++column) {
                EXPECT_NEAR(view(row, column), static_cast<double>(viewF(row, column)), 1e-5) << row << "," << column;
                EXPECT_NEAR(projection(row, column), static_cast<double>(projectionF(row, column)), 1e-4) << row << "," << column;
            }
        }
    }

    TEST(Mat4dTest, KeepsAMillimetreAtAHugeOffset) {
        // A float holds about 7 digits: 1e9 + 0.001 is not representable in it, in a double it is
        const Mat4d m = Mat4d::Translation(Vec3d(1e9, 0.0, 0.0));
        const Vec3d moved = m.TransformPoint(Vec3d(0.001, 0.0, 0.0));
        EXPECT_NEAR(moved.x - 1e9, 0.001, 1e-6);
        EXPECT_NE(m.ToFloat().TransformPoint(Vec3(0.001f, 0.0f, 0.0f)).x - 1e9f, 0.001f);
    }

    TEST(Mat4dTest, InverseOfAnIllConditionedMatrixIsAccurateBeyondFloat) {
        // A stretch of 1e3 against a squash of 1e-3 under turns: the float inverse is rounded to about 1e-7 of its size (1e3), the double one is not
        const Mat4d m = Mat4d::RotationZ(0.3) * Mat4d::Scale(Vec3d(1e3, 1e-3, 1.0)) * Mat4d::RotationX(0.2);
        const Optional<Mat4d> inverse = m.Inverse();
        ASSERT_TRUE(inverse.has_value());
        const Mat4d product = *inverse * m;
        for (size_t row = 0; row < Mat4d::kDimension; ++row) {
            for (size_t column = 0; column < Mat4d::kDimension; ++column) {
                EXPECT_NEAR(product(row, column), row == column ? 1.0 : 0.0, 1e-8) << row << "," << column;
            }
        }

        const Optional<Mat4> floatInverse = m.ToFloat().Inverse();
        ASSERT_TRUE(floatInverse.has_value());
        double floatError = 0.0;
        // Multiplied in double with the unrounded matrix: in a float product the errors cancel exactly unless the compiler contracts to FMA
        const Mat4d floatProduct = Mat4d(*floatInverse) * m;
        for (size_t row = 0; row < Mat4::kDimension; ++row) {
            for (size_t column = 0; column < Mat4::kDimension; ++column) {
                floatError = std::max(floatError, std::abs(floatProduct(row, column) - (row == column ? 1.0 : 0.0)));
            }
        }
        EXPECT_GT(floatError, 1e-4);
    }

    TEST(Mat4dTest, SerializeWritesNamedElementsByRowAndColumn) {
        Mat4d m;
        m(0, 3) = 7.0;
        m(3, 0) = -2.0;
        XmlSerializer serializer;
        ASSERT_TRUE(serializer.BeginObject("value"));
        m.Serialize(serializer);
        serializer.EndObject();
        const String text = serializer.SaveToString();
        EXPECT_NE(text.find("m03=\"7"), String::npos);
        EXPECT_NE(text.find("m30=\"-2"), String::npos);
        EXPECT_NE(text.find("m00=\"1"), String::npos);
        EXPECT_NE(text.find("m33=\"1"), String::npos);
    }

    TEST(Mat4dTest, DeserializeKeepsTheIdentityForAMissingAttribute) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString("<root><value m03=\"5\"/></root>"));
        ASSERT_TRUE(deserializer.BeginObject("value"));
        Mat4d m;
        m.Deserialize(deserializer);
        deserializer.EndObject();
        EXPECT_EQ(m, Mat4d::Translation(Vec3d(5.0, 0.0, 0.0)));
    }

    TEST(Mat4dTest, VisitPropertiesVisitsAllSixteenElementsByRowAndColumn) {
        Mat4d m;
        StepVisitor<double> visitor;
        EXPECT_TRUE(m.VisitProperties(visitor));
        ASSERT_EQ(visitor.names.size(), 16u);
        EXPECT_EQ(visitor.names[0], "m00");
        EXPECT_EQ(visitor.names[1], "m01");
        EXPECT_EQ(visitor.names[4], "m10");
        EXPECT_EQ(visitor.names[15], "m33");
        EXPECT_EQ(m(0, 0), 2.0);
        EXPECT_EQ(m(0, 1), 1.0);
        EXPECT_EQ(m(1, 0), 1.0);
    }

}  // namespace BECore::Tests
