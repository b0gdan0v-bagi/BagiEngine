#include <BECore/Math/Mat4.h>
#include <Common/MathScalarTypes.h>
#include <Common/MathTestSupport.h>
#include <gtest/gtest.h>
#include <numbers>
#include <type_traits>
#include <utility>

namespace BECore::Tests {

    static_assert(Mat4{} == Mat4::Identity());
    static_assert(Mat4::Translation(Vec3(1.0f, 2.0f, 3.0f)).TransformPoint(Vec3(1.0f, 1.0f, 1.0f)) == Vec3(2.0f, 3.0f, 4.0f));
    static_assert(Mat4::Translation(Vec3(1.0f, 2.0f, 3.0f)).TransformDirection(Vec3(1.0f, 1.0f, 1.0f)) == Vec3(1.0f, 1.0f, 1.0f));

    TEST(Mat4Test, CompileTimeChecks) {}

    namespace {

        template <typename TMat, typename TScalar = std::remove_cvref_t<decltype(std::declval<const TMat&>()(0, 0))>>
        void ExpectMatNear(const TMat& actual, const TMat& expected, TScalar tolerance = kDefaultTolerance<TScalar>) {
            for (size_t row = 0; row < TMat::kDimension; ++row) {
                for (size_t column = 0; column < TMat::kDimension; ++column) {
                    EXPECT_NEAR(actual(row, column), expected(row, column), tolerance) << "row " << row << ", column " << column;
                }
            }
        }

        /// A point through a matrix, with the divide by w
        template <typename TMat, typename TVec>
        TVec Project(const TMat& matrix, const TVec& point) {
            return matrix.TransformPoint(point);
        }

        template <typename TMath>
        typename TMath::Mat4Type TestTrs() {
            using Scalar = typename TMath::Scalar;
            using Mat = typename TMath::Mat4Type;
            using Vec = typename TMath::Vec3Type;
            return Mat::Translation(Vec(3, -2, 5)) * Mat::RotationY(Scalar{0.7}) * Mat::RotationX(-Scalar{0.4}) * Mat::Scale(Vec(2, Scalar{0.5}, 3));
        }

        template <typename TMath>
        class Mat4Test : public ::testing::Test {
        protected:
            using Scalar = typename TMath::Scalar;

            static constexpr Scalar kHalfPi = std::numbers::pi_v<Scalar> / Scalar{2};
            static constexpr Scalar kTolerance = kDefaultTolerance<Scalar>;
            static constexpr typename TMath::Vec3Type kAxisX{1, 0, 0};
            static constexpr typename TMath::Vec3Type kAxisY{0, 1, 0};
            static constexpr typename TMath::Vec3Type kAxisZ{0, 0, 1};
        };

        TYPED_TEST_SUITE(Mat4Test, MathTypes, MathTypeNames);

        TYPED_TEST(Mat4Test, DefaultIsIdentity) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            const Mat m;
            for (size_t row = 0; row < Mat::kDimension; ++row) {
                for (size_t column = 0; column < Mat::kDimension; ++column) {
                    EXPECT_EQ(m(row, column), row == column ? Scalar{1} : Scalar{0});
                }
            }
        }

        TYPED_TEST(Mat4Test, IdentityLeavesVectorsAlone) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec4Type = typename TypeParam::Vec4Type;
            const Vec4Type v{1, -2, 3, Scalar{0.5}};
            EXPECT_EQ(Mat::Identity() * v, v);
            EXPECT_EQ(Mat::Identity() * TestTrs<TypeParam>(), TestTrs<TypeParam>());
            EXPECT_EQ(TestTrs<TypeParam>() * Mat::Identity(), TestTrs<TypeParam>());
        }

        TYPED_TEST(Mat4Test, DataIsColumnMajor) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            using Vec4Type = typename TypeParam::Vec4Type;
            const Mat t = Mat::Translation(Vec(7, 8, 9));
            const Scalar* data = t.Data();
            EXPECT_EQ(data[0], Scalar{1});
            EXPECT_EQ(data[5], Scalar{1});
            EXPECT_EQ(data[10], Scalar{1});
            EXPECT_EQ(data[12], Scalar{7});
            EXPECT_EQ(data[13], Scalar{8});
            EXPECT_EQ(data[14], Scalar{9});
            EXPECT_EQ(data[15], Scalar{1});

            // Element (row 1, column 2) is the 10th element, not the 7th
            Mat m;
            m(1, 2) = Scalar{42};
            EXPECT_EQ(m.Data()[2 * 4 + 1], Scalar{42});
            EXPECT_EQ(m.Column(2), Vec4Type(0, 42, 1, 0));
        }

        TYPED_TEST(Mat4Test, FromColumnsFillsTheMemoryInOrder) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            const Mat m = Mat::FromColumns({1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}, {13, 14, 15, 16});
            for (size_t i = 0; i < Mat::kElementCount; ++i) {
                EXPECT_EQ(m.Data()[i], static_cast<Scalar>(i + 1));
            }
            EXPECT_EQ(m(0, 1), Scalar{5});
            EXPECT_EQ(m(3, 0), Scalar{4});
        }

        TYPED_TEST(Mat4Test, TranslationMovesPointsNotDirections) {
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            using Vec4Type = typename TypeParam::Vec4Type;
            const Mat t = Mat::Translation(Vec(1, 2, 3));
            EXPECT_EQ(t.TransformPoint(Vec(1, 1, 1)), Vec(2, 3, 4));
            EXPECT_EQ(t.TransformDirection(Vec(1, 1, 1)), Vec(1, 1, 1));
            EXPECT_EQ(t * Vec4Type(0, 0, 0, 1), Vec4Type(1, 2, 3, 1));
            EXPECT_EQ(t * Vec4Type(0, 0, 0, 0), Vec4Type(0, 0, 0, 0));
        }

        TYPED_TEST(Mat4Test, ScaleScalesEachAxis) {
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Mat s = Mat::Scale(Vec(2, 3, -4));
            EXPECT_EQ(s.TransformPoint(Vec(1, 1, 1)), Vec(2, 3, -4));
        }

        TYPED_TEST(Mat4Test, RotationsAreRightHanded) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            // A quarter turn about an axis takes the next axis (X, Y, Z cyclic) to the one after it
            ExpectVecNear(Mat::RotationX(this->kHalfPi).TransformDirection(this->kAxisY), this->kAxisZ);
            ExpectVecNear(Mat::RotationY(this->kHalfPi).TransformDirection(this->kAxisZ), this->kAxisX);
            ExpectVecNear(Mat::RotationZ(this->kHalfPi).TransformDirection(this->kAxisX), this->kAxisY);
            // +X about +Y goes to -Z
            ExpectVecNear(Mat::RotationY(this->kHalfPi).TransformDirection(this->kAxisX), -this->kAxisZ);
            ExpectVecNear(Mat::RotationX(Scalar{1.234}).TransformDirection(this->kAxisX), this->kAxisX);
            ExpectVecNear(Mat::RotationY(Scalar{1.234}).TransformDirection(this->kAxisY), this->kAxisY);
            ExpectVecNear(Mat::RotationZ(Scalar{1.234}).TransformDirection(this->kAxisZ), this->kAxisZ);
        }

        TYPED_TEST(Mat4Test, RotationKeepsLength) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Vec v{1, 2, 3};
            EXPECT_NEAR(Mat::RotationX(Scalar{0.3}).TransformDirection(v).Length(), v.Length(), this->kTolerance);
            EXPECT_NEAR((Mat::RotationZ(Scalar{2}) * Mat::RotationY(-Scalar{1})).TransformDirection(v).Length(), v.Length(), this->kTolerance);
        }

        TYPED_TEST(Mat4Test, ProductAppliesTheRightOperandFirst) {
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Mat translate = Mat::Translation(Vec(10, 0, 0));
            const Mat rotate = Mat::RotationY(this->kHalfPi);
            // T * R: rotate (1,0,0) to (0,0,-1), then translate
            ExpectVecNear((translate * rotate).TransformPoint(this->kAxisX), Vec(10, 0, -1));
            // R * T: translate to (11,0,0), then rotate
            ExpectVecNear((rotate * translate).TransformPoint(this->kAxisX), Vec(0, 0, -11));
        }

        TYPED_TEST(Mat4Test, ProductIsAssociativeWithVectors) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            using Vec4Type = typename TypeParam::Vec4Type;
            const Mat a = Mat::RotationX(Scalar{0.5});
            const Mat b = Mat::Translation(Vec(1, 2, 3));
            const Vec4Type v{0.5, -1, 2, 1};
            const Vec4Type viaProduct = (a * b) * v;
            const Vec4Type stepwise = a * (b * v);
            EXPECT_NEAR(viaProduct.x, stepwise.x, this->kTolerance);
            EXPECT_NEAR(viaProduct.y, stepwise.y, this->kTolerance);
            EXPECT_NEAR(viaProduct.z, stepwise.z, this->kTolerance);
            EXPECT_NEAR(viaProduct.w, stepwise.w, this->kTolerance);
        }

        TYPED_TEST(Mat4Test, Transposed) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Mat m = TestTrs<TypeParam>();
            const Mat t = m.Transposed();
            for (size_t row = 0; row < Mat::kDimension; ++row) {
                for (size_t column = 0; column < Mat::kDimension; ++column) {
                    EXPECT_EQ(t(row, column), m(column, row));
                }
            }
            EXPECT_EQ(t.Transposed(), m);
            // The translation of a transposed translation moves to the bottom row
            EXPECT_EQ(Mat::Translation(Vec(7, 8, 9)).Transposed().Data()[3], Scalar{7});
        }

        TYPED_TEST(Mat4Test, LookAtPutsTheTargetOnMinusZAtTheDistanceOfTheEye) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Vec eye{3, 4, 5};
            const Vec target{1, 2, 0};
            const Mat view = Mat::LookAt(eye, target, this->kAxisY);
            const Scalar distance = (target - eye).Length();
            ExpectVecNear(view.TransformPoint(target), Vec(0, 0, -distance));
            ExpectVecNear(view.TransformPoint(eye), Vec(0, 0, 0));
        }

        TYPED_TEST(Mat4Test, LookAtDownMinusZFromTheOriginIsIdentity) {
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            ExpectMatNear(Mat::LookAt(Vec(0, 0, 0), Vec(0, 0, -1), this->kAxisY), Mat::Identity());
        }

        TYPED_TEST(Mat4Test, LookAtKeepsUpUpAndRightRight) {
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            // Camera at the origin looking along +X: world up stays view up, world +Z (to its right) is view +X, world +X is straight ahead
            const Mat view = Mat::LookAt(Vec(0, 0, 0), this->kAxisX, this->kAxisY);
            ExpectVecNear(view.TransformDirection(this->kAxisY), this->kAxisY);
            ExpectVecNear(view.TransformDirection(this->kAxisZ), this->kAxisX);
            ExpectVecNear(view.TransformDirection(this->kAxisX), -this->kAxisZ);
        }

        TYPED_TEST(Mat4Test, LookAtIsARigidTransform) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Mat view = Mat::LookAt(Vec(3, 4, 5), Vec(-1, 0, 2), this->kAxisY);
            const Vec a{1, 2, 3};
            const Vec b{-4, Scalar{0.5}, 2};
            EXPECT_NEAR((view.TransformPoint(a) - view.TransformPoint(b)).Length(), (a - b).Length(), TypeParam::kLooseTolerance);
            const Optional<Mat> inverse = view.Inverse();
            ASSERT_TRUE(inverse.has_value());
            ExpectMatNear(*inverse * view, Mat::Identity(), TypeParam::kLooseTolerance);
        }

        TYPED_TEST(Mat4Test, PerspectiveMapsNearToDepthZeroAndFarToDepthOne) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Scalar nearPlane = Scalar{0.5};
            const Scalar farPlane = Scalar{50};
            const Mat projection = Mat::Perspective(Scalar{1}, Scalar{1.5}, nearPlane, farPlane);
            EXPECT_NEAR(Project(projection, Vec(0, 0, -nearPlane)).z, Scalar{0}, this->kTolerance);
            EXPECT_NEAR(Project(projection, Vec(0, 0, -farPlane)).z, Scalar{1}, this->kTolerance);
            const Scalar middle = Project(projection, Vec(0, 0, -10)).z;
            EXPECT_GT(middle, Scalar{0});
            EXPECT_LT(middle, Scalar{1});
            EXPECT_GT(Project(projection, Vec(0, 0, -20)).z, middle);
            EXPECT_LT(Project(projection, Vec(0, 0, -Scalar{0.25})).z, Scalar{0});
            EXPECT_GT(Project(projection, Vec(0, 0, -100)).z, Scalar{1});
        }

        TYPED_TEST(Mat4Test, PerspectiveClipWIsTheDistance) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec4Type = typename TypeParam::Vec4Type;
            const Mat projection = Mat::Perspective(Scalar{1}, Scalar{1}, Scalar{0.1}, Scalar{100});
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, (projection * Vec4Type(1, 2, -7, 1)).w, Scalar{7.0});
        }

        TYPED_TEST(Mat4Test, PerspectiveYIsUp) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Mat projection = Mat::Perspective(Scalar{1}, Scalar{1}, Scalar{0.1}, Scalar{100});
            EXPECT_GT(Project(projection, Vec(0, Scalar{0.5}, -10)).y, Scalar{0});
            EXPECT_LT(Project(projection, Vec(0, -Scalar{0.5}, -10)).y, Scalar{0});
            EXPECT_GT(Project(projection, Vec(Scalar{0.5}, 0, -10)).x, Scalar{0});
        }

        TYPED_TEST(Mat4Test, PerspectiveFrustumEdgeIsOne) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Scalar fovY = Scalar{1.2};
            const Scalar aspect = Scalar{2};
            const Scalar nearPlane = Scalar{0.3};
            const Mat projection = Mat::Perspective(fovY, aspect, nearPlane, Scalar{100});
            const Scalar halfHeight = nearPlane * std::tan(fovY * Scalar{0.5});
            const Scalar halfWidth = halfHeight * aspect;
            const Vec corner = Project(projection, Vec(halfWidth, halfHeight, -nearPlane));
            EXPECT_NEAR(corner.x, Scalar{1}, this->kTolerance);
            EXPECT_NEAR(corner.y, Scalar{1}, this->kTolerance);
            const Vec oppositeCorner = Project(projection, Vec(-halfWidth, -halfHeight, -nearPlane));
            EXPECT_NEAR(oppositeCorner.x, -Scalar{1}, this->kTolerance);
            EXPECT_NEAR(oppositeCorner.y, -Scalar{1}, this->kTolerance);
            // The same edge further away: the frustum is a pyramid
            const Scalar distance = Scalar{25};
            const Vec farEdge = Project(projection, Vec(distance * halfWidth / nearPlane, 0, -distance));
            EXPECT_NEAR(farEdge.x, Scalar{1}, this->kTolerance);
        }

        TYPED_TEST(Mat4Test, OrthographicMapsItsBoxToTheClipVolume) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            using Vec4Type = typename TypeParam::Vec4Type;
            const Mat projection = Mat::Orthographic(-Scalar{2}, Scalar{6}, -Scalar{1}, Scalar{3}, Scalar{1}, Scalar{11});
            ExpectVecNear(Project(projection, Vec(-2, -1, -1)), Vec(-1, -1, 0));
            ExpectVecNear(Project(projection, Vec(6, 3, -11)), Vec(1, 1, 1));
            ExpectVecNear(Project(projection, Vec(2, 1, -6)), Vec(0, 0, Scalar{0.5}));
            EXPECT_PRED_FORMAT2(kScalarEq<Scalar>, (projection * Vec4Type(0, 0, -5, 1)).w, Scalar{1.0});
        }

        TYPED_TEST(Mat4Test, InverseOfTranslationAndScale) {
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Optional<Mat> inverse = (Mat::Translation(Vec(1, 2, 3)) * Mat::Scale(Vec(2, 4, 8))).Inverse();
            ASSERT_TRUE(inverse.has_value());
            ExpectVecNear(inverse->TransformPoint(Vec(3, 6, 11)), Vec(1, 1, 1));
        }

        TYPED_TEST(Mat4Test, InverseOfTrsTimesItselfIsIdentity) {
            using Mat = typename TypeParam::Mat4Type;
            const Mat m = TestTrs<TypeParam>();
            const Optional<Mat> inverse = m.Inverse();
            ASSERT_TRUE(inverse.has_value());
            ExpectMatNear(m * *inverse, Mat::Identity(), TypeParam::kLooseTolerance);
            ExpectMatNear(*inverse * m, Mat::Identity(), TypeParam::kLooseTolerance);
        }

        TYPED_TEST(Mat4Test, InverseOfPerspectiveTimesItselfIsIdentity) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Mat m = Mat::Perspective(Scalar{1}, Scalar{16} / Scalar{9}, Scalar{0.1}, Scalar{100});
            const Optional<Mat> inverse = m.Inverse();
            ASSERT_TRUE(inverse.has_value());
            ExpectMatNear(m * *inverse, Mat::Identity(), TypeParam::kLooseTolerance);
            const Vec viewPoint{1, -2, -8};
            ExpectVecNear(inverse->TransformPoint(Project(m, viewPoint)), viewPoint, TypeParam::kUnprojectTolerance);
        }

        TYPED_TEST(Mat4Test, InverseOfOrthographicTimesItselfIsIdentity) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            const Mat m = Mat::Orthographic(-Scalar{4}, Scalar{4}, -Scalar{3}, Scalar{3}, Scalar{0.1}, Scalar{50});
            const Optional<Mat> inverse = m.Inverse();
            ASSERT_TRUE(inverse.has_value());
            ExpectMatNear(m * *inverse, Mat::Identity(), TypeParam::kLooseTolerance);
        }

        TYPED_TEST(Mat4Test, InverseNeedsPivoting) {
            using Mat = typename TypeParam::Mat4Type;
            // A zero in the first pivot: a swap of two axes plus a translation
            const Mat m = Mat::FromColumns({0, 1, 0, 0}, {1, 0, 0, 0}, {0, 0, 1, 0}, {5, 6, 7, 1});
            const Optional<Mat> inverse = m.Inverse();
            ASSERT_TRUE(inverse.has_value());
            ExpectMatNear(m * *inverse, Mat::Identity());
        }

        TYPED_TEST(Mat4Test, InverseOfASmallUniformScaleExists) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            const Mat m = Mat::Scale(Vec(Scalar{0.01}, Scalar{0.01}, Scalar{0.01}));
            const Optional<Mat> inverse = m.Inverse();
            ASSERT_TRUE(inverse.has_value());
            ExpectVecNear(inverse->TransformPoint(Vec(Scalar{0.01}, Scalar{0.02}, Scalar{0.03})), Vec(1, 2, 3), TypeParam::kLooseTolerance);
        }

        TYPED_TEST(Mat4Test, SingularMatricesHaveNoInverse) {
            using Mat = typename TypeParam::Mat4Type;
            using Vec = typename TypeParam::Vec3Type;
            EXPECT_FALSE(Mat::Scale(Vec(0, 1, 1)).Inverse().has_value());
            EXPECT_FALSE(Mat::Scale(Vec(1, 1, 0)).Inverse().has_value());
            // Two equal columns
            const Mat flat = Mat::FromColumns({1, 2, 3, 0}, {1, 2, 3, 0}, {0, 0, 1, 0}, {0, 0, 0, 1});
            EXPECT_FALSE(flat.Inverse().has_value());
            const Mat zero = Mat::FromColumns({}, {}, {}, {});
            EXPECT_FALSE(zero.Inverse().has_value());
        }

    }  // namespace

}  // namespace BECore::Tests
