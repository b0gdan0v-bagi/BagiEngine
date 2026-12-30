#include <BECore/Animation/TweenManager.h>
#include <BECore/Math/Quat.h>
#include <Common/MathScalarTypes.h>
#include <Common/MathTestSupport.h>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    static_assert(Quat{} == Quat::Identity());
    static_assert(Quat::Identity().Rotate(Vec3(1.0f, 2.0f, 3.0f)) == Vec3(1.0f, 2.0f, 3.0f));
    static_assert(Conjugate(Quat(1.0f, 2.0f, 3.0f, 4.0f)) == Quat(-1.0f, -2.0f, -3.0f, 4.0f));

    TEST(QuatTest, CompileTimeChecks) {}

    namespace {

        template <typename TQuat>
        TQuat Negated(const TQuat& q) {
            return {-q.x, -q.y, -q.z, -q.w};
        }

        /// Rotations, not components: `q` and `-q` are one
        template <typename TQuat>
        void ExpectSameRotation(const TQuat& actual, const TQuat& expected) {
            using TVec = decltype(actual.Rotate({}));
            for (const TVec& axis : {TVec{1, 0, 0}, TVec{0, 1, 0}, TVec{0, 0, 1}}) {
                ExpectVecNear(actual.Rotate(axis), expected.Rotate(axis));
            }
        }

        template <typename TMath>
        class QuatTest : public ::testing::Test {
        protected:
            using Scalar = typename TMath::Scalar;

            static constexpr Scalar kPi = std::numbers::pi_v<Scalar>;
            static constexpr Scalar kHalfPi = kPi / Scalar{2};
            static constexpr Scalar kTolerance = kDefaultTolerance<Scalar>;
            static constexpr typename TMath::Vec3Type kAxisX{1, 0, 0};
            static constexpr typename TMath::Vec3Type kAxisY{0, 1, 0};
            static constexpr typename TMath::Vec3Type kAxisZ{0, 0, 1};
        };

        TYPED_TEST_SUITE(QuatTest, MathTypes, MathTypeNames);

        TYPED_TEST(QuatTest, DefaultIsIdentity) {
            using Mat = typename TypeParam::Mat4Type;
            using Rot = typename TypeParam::QuatType;
            using Vec = typename TypeParam::Vec3Type;
            const Rot q;
            EXPECT_EQ(q, Rot(0, 0, 0, 1));
            ExpectVecNear(q.Rotate(Vec(1, 2, 3)), Vec(1, 2, 3));
            EXPECT_EQ(q.ToMat4(), Mat::Identity());
        }

        TYPED_TEST(QuatTest, FromAxisAngleIsUnit) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            using Vec = typename TypeParam::Vec3Type;
            const Rot q = Rot::FromAxisAngle(Vec(1, 2, 3), Scalar{0.9});
            EXPECT_NEAR(Dot(q, q), Scalar{1}, this->kTolerance);
            // The axis does not need to be unit
            ExpectQuatNear(Rot::FromAxisAngle(Vec(0, 5, 0), Scalar{0.9}), Rot::FromAxisAngle(this->kAxisY, Scalar{0.9}));
        }

        TYPED_TEST(QuatTest, FromAxisAngleOfAZeroAxisIsIdentity) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            using Vec = typename TypeParam::Vec3Type;
            EXPECT_EQ(Rot::FromAxisAngle(Vec{}, Scalar{1}), Rot::Identity());
        }

        TYPED_TEST(QuatTest, QuarterTurnAboutYTurnsXToMinusZ) {
            using Rot = typename TypeParam::QuatType;
            const Rot q = Rot::FromAxisAngle(this->kAxisY, this->kHalfPi);
            ExpectVecNear(q.Rotate(this->kAxisX), -this->kAxisZ);
            ExpectVecNear(q.Rotate(this->kAxisZ), this->kAxisX);
            ExpectVecNear(q.Rotate(this->kAxisY), this->kAxisY);
        }

        TYPED_TEST(QuatTest, QuarterTurnsAreRightHanded) {
            using Rot = typename TypeParam::QuatType;
            ExpectVecNear(Rot::FromAxisAngle(this->kAxisX, this->kHalfPi).Rotate(this->kAxisY), this->kAxisZ);
            ExpectVecNear(Rot::FromAxisAngle(this->kAxisZ, this->kHalfPi).Rotate(this->kAxisX), this->kAxisY);
        }

        TYPED_TEST(QuatTest, RotateMatchesTheMatrix) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            using Vec = typename TypeParam::Vec3Type;
            const Vec axes[] = {this->kAxisX, this->kAxisY, this->kAxisZ, Vec(1, 1, 0), Vec(-1, 2, Scalar{0.5}), Vec(Scalar{0.3}, -Scalar{0.7}, 1)};
            const Scalar angles[] = {0, Scalar{0.4}, this->kHalfPi, Scalar{2.5}, this->kPi, -Scalar{1.3}, 5};
            const Vec v{1, -2, 3};
            for (const Vec& axis : axes) {
                for (const Scalar angle : angles) {
                    const Rot q = Rot::FromAxisAngle(axis, angle);
                    ExpectVecNear(q.Rotate(v), q.ToMat4().TransformDirection(v), TypeParam::kLooseTolerance);
                }
            }
        }

        TYPED_TEST(QuatTest, ToMat4MatchesTheAxisRotationMatrices) {
            using Scalar = typename TypeParam::Scalar;
            using Mat = typename TypeParam::Mat4Type;
            using Rot = typename TypeParam::QuatType;
            const Scalar angle = Scalar{0.8};
            const Mat byX = Rot::FromAxisAngle(this->kAxisX, angle).ToMat4();
            const Mat byY = Rot::FromAxisAngle(this->kAxisY, angle).ToMat4();
            const Mat byZ = Rot::FromAxisAngle(this->kAxisZ, angle).ToMat4();
            for (size_t row = 0; row < Mat::kDimension; ++row) {
                for (size_t column = 0; column < Mat::kDimension; ++column) {
                    EXPECT_NEAR(byX(row, column), Mat::RotationX(angle)(row, column), this->kTolerance);
                    EXPECT_NEAR(byY(row, column), Mat::RotationY(angle)(row, column), this->kTolerance);
                    EXPECT_NEAR(byZ(row, column), Mat::RotationZ(angle)(row, column), this->kTolerance);
                }
            }
        }

        TYPED_TEST(QuatTest, ProductAppliesTheRightOperandFirst) {
            using Rot = typename TypeParam::QuatType;
            using Vec = typename TypeParam::Vec3Type;
            const Rot aboutY = Rot::FromAxisAngle(this->kAxisY, this->kHalfPi);
            const Rot aboutX = Rot::FromAxisAngle(this->kAxisX, this->kHalfPi);
            // X about Y first: (1,0,0) to (0,0,-1); then about X: (0,0,-1) to (0,1,0)
            ExpectVecNear((aboutX * aboutY).Rotate(this->kAxisX), this->kAxisY);
            // X about X first: unchanged; then about Y: to (0,0,-1)
            ExpectVecNear((aboutY * aboutX).Rotate(this->kAxisX), -this->kAxisZ);
            // The same order as the matrices
            const Vec v{1, 2, 3};
            ExpectVecNear((aboutX * aboutY).Rotate(v), (aboutX.ToMat4() * aboutY.ToMat4()).TransformDirection(v), TypeParam::kLooseTolerance);
        }

        TYPED_TEST(QuatTest, ConjugateIsTheInverse) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            using Vec = typename TypeParam::Vec3Type;
            const Rot q = Rot::FromAxisAngle(Vec(1, -2, Scalar{0.5}), Scalar{1.1});
            ExpectQuatNear(q * Conjugate(q), Rot::Identity());
            ExpectQuatNear(Conjugate(q) * q, Rot::Identity());
            const Vec v{4, 5, -6};
            ExpectVecNear(Conjugate(q).Rotate(q.Rotate(v)), v, TypeParam::kLooseTolerance);
        }

        TYPED_TEST(QuatTest, NormalizedHasUnitLength) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            const Rot q = Rot(1, 2, 3, 4).Normalized();
            EXPECT_NEAR(Dot(q, q), Scalar{1}, this->kTolerance);
            EXPECT_NEAR(q.x / q.w, Scalar{0.25}, this->kTolerance);
        }

        TYPED_TEST(QuatTest, NormalizedZeroIsIdentity) {
            using Rot = typename TypeParam::QuatType;
            EXPECT_EQ((Rot{0, 0, 0, 0}).Normalized(), Rot::Identity());
        }

        TYPED_TEST(QuatTest, DotOfEqualUnitQuaternionsIsOne) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            const Rot q = Rot::FromAxisAngle(this->kAxisZ, Scalar{0.3});
            EXPECT_NEAR(Dot(q, q), Scalar{1}, this->kTolerance);
            EXPECT_NEAR(Dot(q, Negated(q)), -Scalar{1}, this->kTolerance);
            EXPECT_NEAR(Dot(Rot::Identity(), Rot::FromAxisAngle(this->kAxisX, this->kPi)), Scalar{0}, this->kTolerance);
        }

        TYPED_TEST(QuatTest, SlerpEndpoints) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            const Rot from = Rot::FromAxisAngle(this->kAxisY, Scalar{0.2});
            const Rot to = Rot::FromAxisAngle(this->kAxisY, Scalar{2});
            ExpectQuatNear(Slerp(from, to, Scalar{0}), from);
            ExpectQuatNear(Slerp(from, to, Scalar{1}), to);
        }

        TYPED_TEST(QuatTest, SlerpMiddleHalvesTheAngle) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            const Rot middle = Slerp(Rot::Identity(), Rot::FromAxisAngle(this->kAxisY, this->kHalfPi), Scalar{0.5});
            ExpectQuatNear(middle, Rot::FromAxisAngle(this->kAxisY, this->kHalfPi * Scalar{0.5}));
            EXPECT_NEAR(Dot(middle, middle), Scalar{1}, this->kTolerance);
        }

        TYPED_TEST(QuatTest, SlerpHasConstantAngularSpeed) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            const Rot from = Rot::FromAxisAngle(this->kAxisX, Scalar{0.1});
            const Rot to = Rot::FromAxisAngle(this->kAxisX, Scalar{1.7});
            for (const Scalar t : {Scalar{0.1}, Scalar{0.25}, Scalar{0.6}, Scalar{0.9}}) {
                ExpectQuatNear(Slerp(from, to, t), Rot::FromAxisAngle(this->kAxisX, Scalar{0.1} + Scalar{1.6} * t));
            }
        }

        TYPED_TEST(QuatTest, SlerpTakesTheShortestPath) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            const Rot from = Rot::Identity();
            const Rot to = Rot::FromAxisAngle(this->kAxisY, this->kHalfPi);
            // -to is the same rotation: the result is the same rotation as with `to` (equal up to the sign)
            const Rot direct = Slerp(from, to, Scalar{0.5});
            const Rot viaNegated = Slerp(from, Negated(to), Scalar{0.5});
            ExpectVecNear(viaNegated.Rotate(this->kAxisX), direct.Rotate(this->kAxisX));
            // Not the long way round: half of a quarter turn, not half of three quarters
            ExpectVecNear(viaNegated.Rotate(this->kAxisX), Rot::FromAxisAngle(this->kAxisY, this->kHalfPi * Scalar{0.5}).Rotate(this->kAxisX));
            ExpectQuatNear(Slerp(from, Negated(to), Scalar{1}), to);
        }

        TYPED_TEST(QuatTest, SlerpOfNearlyEqualQuaternionsStaysUnitAndBetween) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            const Rot from = Rot::FromAxisAngle(this->kAxisZ, Scalar{0.5});
            const Rot to = Rot::FromAxisAngle(this->kAxisZ, Scalar{0.5001});
            const Rot middle = Slerp(from, to, Scalar{0.5});
            EXPECT_NEAR(Dot(middle, middle), Scalar{1}, this->kTolerance);
            ExpectQuatNear(middle, Rot::FromAxisAngle(this->kAxisZ, Scalar{0.50005}), TypeParam::kLooseTolerance);
            ExpectQuatNear(Slerp(from, from, Scalar{0.7}), from);
        }

        TYPED_TEST(QuatTest, VisitPropertiesVisitsXYZWInOrder) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            Rot q{1, 2, 3, 4};
            StepVisitor<Scalar> visitor;
            EXPECT_TRUE(q.VisitProperties(visitor));
            ASSERT_EQ(visitor.names.size(), 4u);
            EXPECT_EQ(visitor.names[0], "x");
            EXPECT_EQ(visitor.names[3], "w");
            EXPECT_EQ(q, Rot(2, 3, 4, 5));
        }

        TYPED_TEST(QuatTest, EulerAppliesRollThenPitchThenYaw) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            using Vec = typename TypeParam::Vec3Type;
            const Vec angles{0.3, -Scalar{1.1}, Scalar{0.7}};
            const Rot expected = Rot::FromAxisAngle(this->kAxisY, angles.y) * Rot::FromAxisAngle(this->kAxisX, angles.x) * Rot::FromAxisAngle(this->kAxisZ, angles.z);
            ExpectQuatNear(Rot::FromEuler(angles), expected);
            // Roll turns X to Y, pitch turns that to Z, yaw turns that to X
            ExpectVecNear(Rot::FromEuler({this->kHalfPi, this->kHalfPi, this->kHalfPi}).Rotate(this->kAxisX), this->kAxisX);
        }

        TYPED_TEST(QuatTest, EulerAnglesRoundTrip) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            using Vec = typename TypeParam::Vec3Type;
            for (const Vec& angles : {Vec{}, Vec{0.3, -Scalar{1.1}, Scalar{0.7}}, Vec{-Scalar{1.2}, 3, -Scalar{2.9}}, Vec{1.5, Scalar{0.4}, 2}, Vec{0, this->kHalfPi, 0}}) {
                ExpectVecNear(Rot::FromEuler(angles).ToEuler(), angles);
            }
        }

        TYPED_TEST(QuatTest, EulerAnglesOfAPitchPastTheVerticalNameTheSameRotation) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            using Vec = typename TypeParam::Vec3Type;
            const Rot q = Rot::FromEuler({2.5, Scalar{0.4}, Scalar{0.3}});
            const Vec angles = q.ToEuler();
            EXPECT_LE(std::abs(angles.x), this->kHalfPi);
            ExpectSameRotation(Rot::FromEuler(angles), q);
            ExpectSameRotation(Rot::FromEuler(Negated(q).ToEuler()), q);
        }

        TYPED_TEST(QuatTest, EulerAtThePoleGivesTheWholeTurnToYaw) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            using Vec = typename TypeParam::Vec3Type;
            for (const Scalar pitch : {this->kHalfPi, -this->kHalfPi}) {
                const Rot q = Rot::FromEuler({pitch, Scalar{0.9}, Scalar{0.4}});
                const Vec angles = q.ToEuler();
                // Looking up, yaw and roll subtract; looking down, they add
                ExpectVecNear(angles, {pitch, pitch > 0 ? Scalar{0.5} : Scalar{1.3}, 0});
                EXPECT_EQ(angles.z, Scalar{0});
                ExpectSameRotation(Rot::FromEuler(angles), q);
            }
        }

        TYPED_TEST(QuatTest, EulerAnglesNextToThePoleKeepTheRotation) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            for (const Scalar distance : TypeParam::kPoleDistances) {
                for (const Scalar pitch : {this->kHalfPi - distance, distance - this->kHalfPi}) {
                    const Rot q = Rot::FromEuler({pitch, -2, 1});
                    ExpectSameRotation(Rot::FromEuler(q.ToEuler()), q);
                }
            }
        }

        TYPED_TEST(QuatTest, LerpGivesBackItsEndsAndSlerpsBetween) {
            using Scalar = typename TypeParam::Scalar;
            using Rot = typename TypeParam::QuatType;
            const Rot from = Rot::FromAxisAngle(this->kAxisY, Scalar{0.2});
            // The far twin of the target, which `Slerp` would negate
            const Rot to = Negated(Rot::FromAxisAngle(this->kAxisY, Scalar{1.2}));
            EXPECT_EQ(Lerp(from, to, Scalar{0}), from);
            EXPECT_EQ(Lerp(from, to, Scalar{1}), to);
            ExpectQuatNear(Lerp(from, to, Scalar{0.5}), Rot::FromAxisAngle(this->kAxisY, Scalar{0.7}));
            // An overshooting ease goes past the target
            ExpectQuatNear(Lerp(from, to, Scalar{1.1}), Rot::FromAxisAngle(this->kAxisY, Scalar{1.3}));
        }

    }  // namespace

    TEST(QuatTest, FromMatrixTakesTheTurnOutOfAScaledAndAMirroredMatrix) {
        constexpr Vec3 kAxisX{1.0f, 0.0f, 0.0f};
        constexpr Vec3 kAxisY{0.0f, 1.0f, 0.0f};
        constexpr Vec3 kAxisZ{0.0f, 0.0f, 1.0f};
        // Turns that reach each of the four branches by the largest component
        for (const Quat& turn : {Quat::FromAxisAngle({1.0f, 2.0f, 3.0f}, 0.7f), Quat::FromAxisAngle(kAxisX, 3.0f), Quat::FromAxisAngle(kAxisY, 3.0f), Quat::FromAxisAngle(kAxisZ, 3.0f)}) {
            for (const Vec3& scale : {Vec3{2.0f, 3.0f, 0.5f}, Vec3{2.0f, 3.0f, -0.5f}}) {
                const Quat found = Quat::FromMatrix(turn.ToMat4() * Mat4::Scale(scale));

                EXPECT_NEAR(std::abs(Dot(found, turn)), 1.0f, kVecTolerance) << scale.z;
            }
        }
        EXPECT_EQ(Quat::FromMatrix(Mat4::Scale({0.0f, 1.0f, 1.0f})), Quat::Identity());
    }

    TEST(QuatTest, XmlRoundTrip) {
        const Quat original = Quat::FromAxisAngle(Vec3(1.0f, 2.0f, 3.0f), 0.75f);
        const auto loaded = RoundTripThroughXml(original);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(*loaded, original);
    }

    TEST(QuatTest, TweenEndsExactlyOnTheTarget) {
        TweenManager tweens;
        const Quat to = Negated(Quat::FromAxisAngle(Vec3(1.0f, 2.0f, 3.0f), 1.0f));
        Quat value;
        tweens.Start<Quat>(Quat::Identity(), to, {.duration = 0.5f}, [&value](const Quat& q) { value = q; });
        tweens.Advance(0.25f);
        ExpectSameRotation(value, Quat::FromAxisAngle(Vec3(1.0f, 2.0f, 3.0f), 0.5f));
        tweens.Advance(0.25f);
        EXPECT_EQ(value, to);
    }

}  // namespace BECore::Tests
