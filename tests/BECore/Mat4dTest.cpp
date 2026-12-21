#include <BECore/Math/Mat4.h>
#include <BECore/Math/Mat4d.h>
#include <Common/MathTestSupport.h>
#include <gtest/gtest.h>
#include <numbers>
#include <type_traits>

namespace BECore::Tests {

    static_assert(!std::is_convertible_v<Mat4, Mat4d> && !std::is_convertible_v<Mat4d, Mat4>);
    static_assert(std::is_constructible_v<Mat4d, Mat4>);
    static_assert(Mat4d{} == Mat4d::Identity());
    static_assert(Mat4d::Translation(Vec3d(1.0, 2.0, 3.0)).TransformPoint(Vec3d(1.0, 1.0, 1.0)) == Vec3d(2.0, 3.0, 4.0));
    static_assert(Mat4d::Translation(Vec3d(1.0, 2.0, 3.0)).TransformDirection(Vec3d(1.0, 1.0, 1.0)) == Vec3d(1.0, 1.0, 1.0));

    namespace {

        constexpr double kPi = std::numbers::pi;
        constexpr double kHalfPi = kPi * 0.5;
        constexpr double kTolerance = 1e-12;

        constexpr Vec3d kAxisX{1.0, 0.0, 0.0};
        constexpr Vec3d kAxisY{0.0, 1.0, 0.0};
        constexpr Vec3d kAxisZ{0.0, 0.0, 1.0};

        void ExpectVecNear(const Vec3d& actual, const Vec3d& expected, double tolerance = kTolerance) {
            EXPECT_NEAR(actual.x, expected.x, tolerance);
            EXPECT_NEAR(actual.y, expected.y, tolerance);
            EXPECT_NEAR(actual.z, expected.z, tolerance);
        }

        void ExpectMatNear(const Mat4d& actual, const Mat4d& expected, double tolerance = kTolerance) {
            for (size_t row = 0; row < Mat4d::kDimension; ++row) {
                for (size_t column = 0; column < Mat4d::kDimension; ++column) {
                    EXPECT_NEAR(actual(row, column), expected(row, column), tolerance) << "row " << row << ", column " << column;
                }
            }
        }

        /// A point through a matrix, with the divide by w
        Vec3d Project(const Mat4d& matrix, const Vec3d& point) {
            return matrix.TransformPoint(point);
        }

        Mat4d TestTrs() {
            return Mat4d::Translation(Vec3d(3.0, -2.0, 5.0)) * Mat4d::RotationY(0.7) * Mat4d::RotationX(-0.4) * Mat4d::Scale(Vec3d(2.0, 0.5, 3.0));
        }

    }  // namespace

    TEST(Mat4dTest, CompileTimeChecks) {}

    TEST(Mat4dTest, DefaultIsIdentity) {
        const Mat4d m;
        for (size_t row = 0; row < Mat4d::kDimension; ++row) {
            for (size_t column = 0; column < Mat4d::kDimension; ++column) {
                EXPECT_EQ(m(row, column), row == column ? 1.0 : 0.0);
            }
        }
    }

    TEST(Mat4dTest, IdentityLeavesVectorsAlone) {
        const Vec4d v{1.0, -2.0, 3.0, 0.5};
        EXPECT_EQ(Mat4d::Identity() * v, v);
        EXPECT_EQ(Mat4d::Identity() * TestTrs(), TestTrs());
        EXPECT_EQ(TestTrs() * Mat4d::Identity(), TestTrs());
    }

    TEST(Mat4dTest, DataIsColumnMajor) {
        const Mat4d t = Mat4d::Translation(Vec3d(7.0, 8.0, 9.0));
        const double* data = t.Data();
        EXPECT_EQ(data[0], 1.0);
        EXPECT_EQ(data[5], 1.0);
        EXPECT_EQ(data[10], 1.0);
        EXPECT_EQ(data[12], 7.0);
        EXPECT_EQ(data[13], 8.0);
        EXPECT_EQ(data[14], 9.0);
        EXPECT_EQ(data[15], 1.0);

        // Element (row 1, column 2) is the 10th element, not the 7th
        Mat4d m;
        m(1, 2) = 42.0;
        EXPECT_EQ(m.Data()[2 * 4 + 1], 42.0);
        EXPECT_EQ(m.Column(2), Vec4d(0.0, 42.0, 1.0, 0.0));
    }

    TEST(Mat4dTest, FromColumnsFillsTheMemoryInOrder) {
        const Mat4d m = Mat4d::FromColumns({1.0, 2.0, 3.0, 4.0}, {5.0, 6.0, 7.0, 8.0}, {9.0, 10.0, 11.0, 12.0}, {13.0, 14.0, 15.0, 16.0});
        for (size_t i = 0; i < Mat4d::kElementCount; ++i) {
            EXPECT_EQ(m.Data()[i], static_cast<double>(i + 1));
        }
        EXPECT_EQ(m(0, 1), 5.0);
        EXPECT_EQ(m(3, 0), 4.0);
    }

    TEST(Mat4dTest, TranslationMovesPointsNotDirections) {
        const Mat4d t = Mat4d::Translation(Vec3d(1.0, 2.0, 3.0));
        EXPECT_EQ(t.TransformPoint(Vec3d(1.0, 1.0, 1.0)), Vec3d(2.0, 3.0, 4.0));
        EXPECT_EQ(t.TransformDirection(Vec3d(1.0, 1.0, 1.0)), Vec3d(1.0, 1.0, 1.0));
        EXPECT_EQ(t * Vec4d(0.0, 0.0, 0.0, 1.0), Vec4d(1.0, 2.0, 3.0, 1.0));
        EXPECT_EQ(t * Vec4d(0.0, 0.0, 0.0, 0.0), Vec4d(0.0, 0.0, 0.0, 0.0));
    }

    TEST(Mat4dTest, ScaleScalesEachAxis) {
        const Mat4d s = Mat4d::Scale(Vec3d(2.0, 3.0, -4.0));
        EXPECT_EQ(s.TransformPoint(Vec3d(1.0, 1.0, 1.0)), Vec3d(2.0, 3.0, -4.0));
    }

    TEST(Mat4dTest, RotationsAreRightHanded) {
        // A quarter turn about an axis takes the next axis (X, Y, Z cyclic) to the one after it
        ExpectVecNear(Mat4d::RotationX(kHalfPi).TransformDirection(kAxisY), kAxisZ);
        ExpectVecNear(Mat4d::RotationY(kHalfPi).TransformDirection(kAxisZ), kAxisX);
        ExpectVecNear(Mat4d::RotationZ(kHalfPi).TransformDirection(kAxisX), kAxisY);
        // +X about +Y goes to -Z
        ExpectVecNear(Mat4d::RotationY(kHalfPi).TransformDirection(kAxisX), -kAxisZ);
        ExpectVecNear(Mat4d::RotationX(1.234).TransformDirection(kAxisX), kAxisX);
        ExpectVecNear(Mat4d::RotationY(1.234).TransformDirection(kAxisY), kAxisY);
        ExpectVecNear(Mat4d::RotationZ(1.234).TransformDirection(kAxisZ), kAxisZ);
    }

    TEST(Mat4dTest, RotationKeepsLength) {
        const Vec3d v{1.0, 2.0, 3.0};
        EXPECT_NEAR(Mat4d::RotationX(0.3).TransformDirection(v).Length(), v.Length(), kTolerance);
        EXPECT_NEAR((Mat4d::RotationZ(2.0) * Mat4d::RotationY(-1.0)).TransformDirection(v).Length(), v.Length(), kTolerance);
    }

    TEST(Mat4dTest, ProductAppliesTheRightOperandFirst) {
        const Mat4d translate = Mat4d::Translation(Vec3d(10.0, 0.0, 0.0));
        const Mat4d rotate = Mat4d::RotationY(kHalfPi);
        // T * R: rotate (1,0,0) to (0,0,-1), then translate
        ExpectVecNear((translate * rotate).TransformPoint(kAxisX), Vec3d(10.0, 0.0, -1.0));
        // R * T: translate to (11,0,0), then rotate
        ExpectVecNear((rotate * translate).TransformPoint(kAxisX), Vec3d(0.0, 0.0, -11.0));
    }

    TEST(Mat4dTest, ProductIsAssociativeWithVectors) {
        const Mat4d a = Mat4d::RotationX(0.5);
        const Mat4d b = Mat4d::Translation(Vec3d(1.0, 2.0, 3.0));
        const Vec4d v{0.5, -1.0, 2.0, 1.0};
        const Vec4d viaProduct = (a * b) * v;
        const Vec4d stepwise = a * (b * v);
        EXPECT_NEAR(viaProduct.x, stepwise.x, kTolerance);
        EXPECT_NEAR(viaProduct.y, stepwise.y, kTolerance);
        EXPECT_NEAR(viaProduct.z, stepwise.z, kTolerance);
        EXPECT_NEAR(viaProduct.w, stepwise.w, kTolerance);
    }

    TEST(Mat4dTest, Transposed) {
        const Mat4d m = TestTrs();
        const Mat4d t = m.Transposed();
        for (size_t row = 0; row < Mat4d::kDimension; ++row) {
            for (size_t column = 0; column < Mat4d::kDimension; ++column) {
                EXPECT_EQ(t(row, column), m(column, row));
            }
        }
        EXPECT_EQ(t.Transposed(), m);
        // The translation of a transposed translation moves to the bottom row
        EXPECT_EQ(Mat4d::Translation(Vec3d(7.0, 8.0, 9.0)).Transposed().Data()[3], 7.0);
    }

    TEST(Mat4dTest, LookAtPutsTheTargetOnMinusZAtTheDistanceOfTheEye) {
        const Vec3d eye{3.0, 4.0, 5.0};
        const Vec3d target{1.0, 2.0, 0.0};
        const Mat4d view = Mat4d::LookAt(eye, target, kAxisY);
        const double distance = (target - eye).Length();
        ExpectVecNear(view.TransformPoint(target), Vec3d(0.0, 0.0, -distance));
        ExpectVecNear(view.TransformPoint(eye), Vec3d(0.0, 0.0, 0.0));
    }

    TEST(Mat4dTest, LookAtDownMinusZFromTheOriginIsIdentity) {
        ExpectMatNear(Mat4d::LookAt(Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 0.0, -1.0), kAxisY), Mat4d::Identity());
    }

    TEST(Mat4dTest, LookAtKeepsUpUpAndRightRight) {
        // Camera at the origin looking along +X: world up stays view up, world +Z (to its right) is view +X, world +X is straight ahead
        const Mat4d view = Mat4d::LookAt(Vec3d(0.0, 0.0, 0.0), kAxisX, kAxisY);
        ExpectVecNear(view.TransformDirection(kAxisY), kAxisY);
        ExpectVecNear(view.TransformDirection(kAxisZ), kAxisX);
        ExpectVecNear(view.TransformDirection(kAxisX), -kAxisZ);
    }

    TEST(Mat4dTest, LookAtIsARigidTransform) {
        const Mat4d view = Mat4d::LookAt(Vec3d(3.0, 4.0, 5.0), Vec3d(-1.0, 0.0, 2.0), kAxisY);
        const Vec3d a{1.0, 2.0, 3.0};
        const Vec3d b{-4.0, 0.5, 2.0};
        EXPECT_NEAR((view.TransformPoint(a) - view.TransformPoint(b)).Length(), (a - b).Length(), 1e-10);
        const Optional<Mat4d> inverse = view.Inverse();
        ASSERT_TRUE(inverse.has_value());
        ExpectMatNear(*inverse * view, Mat4d::Identity(), 1e-10);
    }

    TEST(Mat4dTest, PerspectiveMapsNearToDepthZeroAndFarToDepthOne) {
        const double nearPlane = 0.5;
        const double farPlane = 50.0;
        const Mat4d projection = Mat4d::Perspective(1.0, 1.5, nearPlane, farPlane);
        EXPECT_NEAR(Project(projection, Vec3d(0.0, 0.0, -nearPlane)).z, 0.0, kTolerance);
        EXPECT_NEAR(Project(projection, Vec3d(0.0, 0.0, -farPlane)).z, 1.0, kTolerance);
        const double middle = Project(projection, Vec3d(0.0, 0.0, -10.0)).z;
        EXPECT_GT(middle, 0.0);
        EXPECT_LT(middle, 1.0);
        EXPECT_GT(Project(projection, Vec3d(0.0, 0.0, -20.0)).z, middle);
        EXPECT_LT(Project(projection, Vec3d(0.0, 0.0, -0.25)).z, 0.0);
        EXPECT_GT(Project(projection, Vec3d(0.0, 0.0, -100.0)).z, 1.0);
    }

    TEST(Mat4dTest, PerspectiveClipWIsTheDistance) {
        const Mat4d projection = Mat4d::Perspective(1.0, 1.0, 0.1, 100.0);
        EXPECT_DOUBLE_EQ((projection * Vec4d(1.0, 2.0, -7.0, 1.0)).w, 7.0);
    }

    TEST(Mat4dTest, PerspectiveYIsUp) {
        const Mat4d projection = Mat4d::Perspective(1.0, 1.0, 0.1, 100.0);
        EXPECT_GT(Project(projection, Vec3d(0.0, 0.5, -10.0)).y, 0.0);
        EXPECT_LT(Project(projection, Vec3d(0.0, -0.5, -10.0)).y, 0.0);
        EXPECT_GT(Project(projection, Vec3d(0.5, 0.0, -10.0)).x, 0.0);
    }

    TEST(Mat4dTest, PerspectiveFrustumEdgeIsOne) {
        const double fovY = 1.2;
        const double aspect = 2.0;
        const double nearPlane = 0.3;
        const Mat4d projection = Mat4d::Perspective(fovY, aspect, nearPlane, 100.0);
        const double halfHeight = nearPlane * std::tan(fovY * 0.5);
        const double halfWidth = halfHeight * aspect;
        const Vec3d corner = Project(projection, Vec3d(halfWidth, halfHeight, -nearPlane));
        EXPECT_NEAR(corner.x, 1.0, kTolerance);
        EXPECT_NEAR(corner.y, 1.0, kTolerance);
        const Vec3d oppositeCorner = Project(projection, Vec3d(-halfWidth, -halfHeight, -nearPlane));
        EXPECT_NEAR(oppositeCorner.x, -1.0, kTolerance);
        EXPECT_NEAR(oppositeCorner.y, -1.0, kTolerance);
        // The same edge further away: the frustum is a pyramid
        const double distance = 25.0;
        const Vec3d farEdge = Project(projection, Vec3d(distance * halfWidth / nearPlane, 0.0, -distance));
        EXPECT_NEAR(farEdge.x, 1.0, kTolerance);
    }

    TEST(Mat4dTest, OrthographicMapsItsBoxToTheClipVolume) {
        const Mat4d projection = Mat4d::Orthographic(-2.0, 6.0, -1.0, 3.0, 1.0, 11.0);
        ExpectVecNear(Project(projection, Vec3d(-2.0, -1.0, -1.0)), Vec3d(-1.0, -1.0, 0.0));
        ExpectVecNear(Project(projection, Vec3d(6.0, 3.0, -11.0)), Vec3d(1.0, 1.0, 1.0));
        ExpectVecNear(Project(projection, Vec3d(2.0, 1.0, -6.0)), Vec3d(0.0, 0.0, 0.5));
        EXPECT_DOUBLE_EQ((projection * Vec4d(0.0, 0.0, -5.0, 1.0)).w, 1.0);
    }

    TEST(Mat4dTest, InverseOfTranslationAndScale) {
        const Optional<Mat4d> inverse = (Mat4d::Translation(Vec3d(1.0, 2.0, 3.0)) * Mat4d::Scale(Vec3d(2.0, 4.0, 8.0))).Inverse();
        ASSERT_TRUE(inverse.has_value());
        ExpectVecNear(inverse->TransformPoint(Vec3d(3.0, 6.0, 11.0)), Vec3d(1.0, 1.0, 1.0));
    }

    TEST(Mat4dTest, InverseOfTrsTimesItselfIsIdentity) {
        const Mat4d m = TestTrs();
        const Optional<Mat4d> inverse = m.Inverse();
        ASSERT_TRUE(inverse.has_value());
        ExpectMatNear(m * *inverse, Mat4d::Identity(), 1e-10);
        ExpectMatNear(*inverse * m, Mat4d::Identity(), 1e-10);
    }

    TEST(Mat4dTest, InverseOfPerspectiveTimesItselfIsIdentity) {
        const Mat4d m = Mat4d::Perspective(1.0, 16.0 / 9.0, 0.1, 100.0);
        const Optional<Mat4d> inverse = m.Inverse();
        ASSERT_TRUE(inverse.has_value());
        ExpectMatNear(m * *inverse, Mat4d::Identity(), 1e-10);
        const Vec3d viewPoint{1.0, -2.0, -8.0};
        ExpectVecNear(inverse->TransformPoint(Project(m, viewPoint)), viewPoint, 1e-10);
    }

    TEST(Mat4dTest, InverseOfOrthographicTimesItselfIsIdentity) {
        const Mat4d m = Mat4d::Orthographic(-4.0, 4.0, -3.0, 3.0, 0.1, 50.0);
        const Optional<Mat4d> inverse = m.Inverse();
        ASSERT_TRUE(inverse.has_value());
        ExpectMatNear(m * *inverse, Mat4d::Identity(), 1e-10);
    }

    TEST(Mat4dTest, InverseNeedsPivoting) {
        // A zero in the first pivot: a swap of two axes plus a translation
        const Mat4d m = Mat4d::FromColumns({0.0, 1.0, 0.0, 0.0}, {1.0, 0.0, 0.0, 0.0}, {0.0, 0.0, 1.0, 0.0}, {5.0, 6.0, 7.0, 1.0});
        const Optional<Mat4d> inverse = m.Inverse();
        ASSERT_TRUE(inverse.has_value());
        ExpectMatNear(m * *inverse, Mat4d::Identity());
    }

    TEST(Mat4dTest, InverseOfASmallUniformScaleExists) {
        const Mat4d m = Mat4d::Scale(Vec3d(0.01, 0.01, 0.01));
        const Optional<Mat4d> inverse = m.Inverse();
        ASSERT_TRUE(inverse.has_value());
        ExpectVecNear(inverse->TransformPoint(Vec3d(0.01, 0.02, 0.03)), Vec3d(1.0, 2.0, 3.0), 1e-10);
    }

    TEST(Mat4dTest, SingularMatricesHaveNoInverse) {
        EXPECT_FALSE(Mat4d::Scale(Vec3d(0.0, 1.0, 1.0)).Inverse().has_value());
        EXPECT_FALSE(Mat4d::Scale(Vec3d(1.0, 1.0, 0.0)).Inverse().has_value());
        // Two equal columns
        const Mat4d flat = Mat4d::FromColumns({1.0, 2.0, 3.0, 0.0}, {1.0, 2.0, 3.0, 0.0}, {0.0, 0.0, 1.0, 0.0}, {0.0, 0.0, 0.0, 1.0});
        EXPECT_FALSE(flat.Inverse().has_value());
        const Mat4d zero = Mat4d::FromColumns({}, {}, {}, {});
        EXPECT_FALSE(zero.Inverse().has_value());
    }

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

    TEST(Mat4dTest, XmlRoundTripIsBitExact) {
        Mat4d m = Mat4d::RotationY(0.7) * Mat4d::Translation(Vec3d(1.0 + 1e-12, 1e300, -1e-17));
        m(3, 3) = 0.1 + 1e-12;
        const auto loaded = RoundTripThroughXml(m);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(*loaded, m);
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
