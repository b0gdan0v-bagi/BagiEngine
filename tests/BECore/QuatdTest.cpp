#include <BECore/Animation/Lerp.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Quatd.h>
#include <Common/MathTestSupport.h>
#include <gtest/gtest.h>
#include <numbers>
#include <type_traits>

namespace BECore::Tests {

    static_assert(Tweenable<Quatd>);
    static_assert(!std::is_convertible_v<Quat, Quatd> && !std::is_convertible_v<Quatd, Quat>);
    static_assert(std::is_constructible_v<Quatd, Quat>);
    static_assert(Quatd{} == Quatd::Identity());
    static_assert(Quatd::Identity().Rotate(Vec3d(1.0, 2.0, 3.0)) == Vec3d(1.0, 2.0, 3.0));
    static_assert(Conjugate(Quatd(1.0, 2.0, 3.0, 4.0)) == Quatd(-1.0, -2.0, -3.0, 4.0));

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

        void ExpectQuatdNear(const Quatd& actual, const Quatd& expected, double tolerance = kTolerance) {
            EXPECT_NEAR(actual.x, expected.x, tolerance);
            EXPECT_NEAR(actual.y, expected.y, tolerance);
            EXPECT_NEAR(actual.z, expected.z, tolerance);
            EXPECT_NEAR(actual.w, expected.w, tolerance);
        }

        Quatd Negated(const Quatd& q) {
            return {-q.x, -q.y, -q.z, -q.w};
        }

        /// Rotations, not components: `q` and `-q` are one
        void ExpectSameRotation(const Quatd& actual, const Quatd& expected) {
            for (const Vec3d& axis : {kAxisX, kAxisY, kAxisZ}) {
                ExpectVecNear(actual.Rotate(axis), expected.Rotate(axis));
            }
        }

    }  // namespace

    TEST(QuatdTest, CompileTimeChecks) {}

    TEST(QuatdTest, DefaultIsIdentity) {
        const Quatd q;
        EXPECT_EQ(q, Quatd(0.0, 0.0, 0.0, 1.0));
        ExpectVecNear(q.Rotate(Vec3d(1.0, 2.0, 3.0)), Vec3d(1.0, 2.0, 3.0));
        EXPECT_EQ(q.ToMat4(), Mat4d::Identity());
    }

    TEST(QuatdTest, FromAxisAngleIsUnit) {
        const Quatd q = Quatd::FromAxisAngle(Vec3d(1.0, 2.0, 3.0), 0.9);
        EXPECT_NEAR(Dot(q, q), 1.0, kTolerance);
        // The axis does not need to be unit
        ExpectQuatdNear(Quatd::FromAxisAngle(Vec3d(0.0, 5.0, 0.0), 0.9), Quatd::FromAxisAngle(kAxisY, 0.9));
    }

    TEST(QuatdTest, FromAxisAngleOfAZeroAxisIsIdentity) {
        EXPECT_EQ(Quatd::FromAxisAngle(Vec3d{}, 1.0), Quatd::Identity());
    }

    TEST(QuatdTest, QuarterTurnAboutYTurnsXToMinusZ) {
        const Quatd q = Quatd::FromAxisAngle(kAxisY, kHalfPi);
        ExpectVecNear(q.Rotate(kAxisX), -kAxisZ);
        ExpectVecNear(q.Rotate(kAxisZ), kAxisX);
        ExpectVecNear(q.Rotate(kAxisY), kAxisY);
    }

    TEST(QuatdTest, QuarterTurnsAreRightHanded) {
        ExpectVecNear(Quatd::FromAxisAngle(kAxisX, kHalfPi).Rotate(kAxisY), kAxisZ);
        ExpectVecNear(Quatd::FromAxisAngle(kAxisZ, kHalfPi).Rotate(kAxisX), kAxisY);
    }

    TEST(QuatdTest, RotateMatchesTheMatrix) {
        const Vec3d axes[] = {kAxisX, kAxisY, kAxisZ, Vec3d(1.0, 1.0, 0.0), Vec3d(-1.0, 2.0, 0.5), Vec3d(0.3, -0.7, 1.0)};
        const double angles[] = {0.0, 0.4, kHalfPi, 2.5, kPi, -1.3, 5.0};
        const Vec3d v{1.0, -2.0, 3.0};
        for (const Vec3d& axis : axes) {
            for (const double angle : angles) {
                const Quatd q = Quatd::FromAxisAngle(axis, angle);
                ExpectVecNear(q.Rotate(v), q.ToMat4().TransformDirection(v), 1e-10);
            }
        }
    }

    TEST(QuatdTest, ToMat4MatchesTheAxisRotationMatrices) {
        const double angle = 0.8;
        const Mat4d byX = Quatd::FromAxisAngle(kAxisX, angle).ToMat4();
        const Mat4d byY = Quatd::FromAxisAngle(kAxisY, angle).ToMat4();
        const Mat4d byZ = Quatd::FromAxisAngle(kAxisZ, angle).ToMat4();
        for (size_t row = 0; row < Mat4d::kDimension; ++row) {
            for (size_t column = 0; column < Mat4d::kDimension; ++column) {
                EXPECT_NEAR(byX(row, column), Mat4d::RotationX(angle)(row, column), kTolerance);
                EXPECT_NEAR(byY(row, column), Mat4d::RotationY(angle)(row, column), kTolerance);
                EXPECT_NEAR(byZ(row, column), Mat4d::RotationZ(angle)(row, column), kTolerance);
            }
        }
    }

    TEST(QuatdTest, ProductAppliesTheRightOperandFirst) {
        const Quatd aboutY = Quatd::FromAxisAngle(kAxisY, kHalfPi);
        const Quatd aboutX = Quatd::FromAxisAngle(kAxisX, kHalfPi);
        // X about Y first: (1,0,0) to (0,0,-1); then about X: (0,0,-1) to (0,1,0)
        ExpectVecNear((aboutX * aboutY).Rotate(kAxisX), kAxisY);
        // X about X first: unchanged; then about Y: to (0,0,-1)
        ExpectVecNear((aboutY * aboutX).Rotate(kAxisX), -kAxisZ);
        // The same order as the matrices
        const Vec3d v{1.0, 2.0, 3.0};
        ExpectVecNear((aboutX * aboutY).Rotate(v), (aboutX.ToMat4() * aboutY.ToMat4()).TransformDirection(v), 1e-10);
    }

    TEST(QuatdTest, ConjugateIsTheInverse) {
        const Quatd q = Quatd::FromAxisAngle(Vec3d(1.0, -2.0, 0.5), 1.1);
        ExpectQuatdNear(q * Conjugate(q), Quatd::Identity());
        ExpectQuatdNear(Conjugate(q) * q, Quatd::Identity());
        const Vec3d v{4.0, 5.0, -6.0};
        ExpectVecNear(Conjugate(q).Rotate(q.Rotate(v)), v, 1e-10);
    }

    TEST(QuatdTest, NormalizedHasUnitLength) {
        const Quatd q = Quatd(1.0, 2.0, 3.0, 4.0).Normalized();
        EXPECT_NEAR(Dot(q, q), 1.0, kTolerance);
        EXPECT_NEAR(q.x / q.w, 0.25, kTolerance);
    }

    TEST(QuatdTest, NormalizedZeroIsIdentity) {
        EXPECT_EQ((Quatd{0.0, 0.0, 0.0, 0.0}).Normalized(), Quatd::Identity());
    }

    TEST(QuatdTest, DotOfEqualUnitQuaternionsIsOne) {
        const Quatd q = Quatd::FromAxisAngle(kAxisZ, 0.3);
        EXPECT_NEAR(Dot(q, q), 1.0, kTolerance);
        EXPECT_NEAR(Dot(q, Negated(q)), -1.0, kTolerance);
        EXPECT_NEAR(Dot(Quatd::Identity(), Quatd::FromAxisAngle(kAxisX, kPi)), 0.0, kTolerance);
    }

    TEST(QuatdTest, SlerpEndpoints) {
        const Quatd from = Quatd::FromAxisAngle(kAxisY, 0.2);
        const Quatd to = Quatd::FromAxisAngle(kAxisY, 2.0);
        ExpectQuatdNear(Slerp(from, to, 0.0), from);
        ExpectQuatdNear(Slerp(from, to, 1.0), to);
    }

    TEST(QuatdTest, SlerpMiddleHalvesTheAngle) {
        const Quatd middle = Slerp(Quatd::Identity(), Quatd::FromAxisAngle(kAxisY, kHalfPi), 0.5);
        ExpectQuatdNear(middle, Quatd::FromAxisAngle(kAxisY, kHalfPi * 0.5));
        EXPECT_NEAR(Dot(middle, middle), 1.0, kTolerance);
    }

    TEST(QuatdTest, SlerpHasConstantAngularSpeed) {
        const Quatd from = Quatd::FromAxisAngle(kAxisX, 0.1);
        const Quatd to = Quatd::FromAxisAngle(kAxisX, 1.7);
        for (const double t : {0.1, 0.25, 0.6, 0.9}) {
            ExpectQuatdNear(Slerp(from, to, t), Quatd::FromAxisAngle(kAxisX, 0.1 + 1.6 * t));
        }
    }

    TEST(QuatdTest, SlerpTakesTheShortestPath) {
        const Quatd from = Quatd::Identity();
        const Quatd to = Quatd::FromAxisAngle(kAxisY, kHalfPi);
        // -to is the same rotation: the result is the same rotation as with `to` (equal up to the sign)
        const Quatd direct = Slerp(from, to, 0.5);
        const Quatd viaNegated = Slerp(from, Negated(to), 0.5);
        ExpectVecNear(viaNegated.Rotate(kAxisX), direct.Rotate(kAxisX));
        // Not the long way round: half of a quarter turn, not half of three quarters
        ExpectVecNear(viaNegated.Rotate(kAxisX), Quatd::FromAxisAngle(kAxisY, kHalfPi * 0.5).Rotate(kAxisX));
        ExpectQuatdNear(Slerp(from, Negated(to), 1.0), to);
    }

    TEST(QuatdTest, SlerpOfNearlyEqualQuaternionsStaysUnitAndBetween) {
        const Quatd from = Quatd::FromAxisAngle(kAxisZ, 0.5);
        const Quatd to = Quatd::FromAxisAngle(kAxisZ, 0.5001);
        const Quatd middle = Slerp(from, to, 0.5);
        EXPECT_NEAR(Dot(middle, middle), 1.0, kTolerance);
        ExpectQuatdNear(middle, Quatd::FromAxisAngle(kAxisZ, 0.50005), 1e-10);
        ExpectQuatdNear(Slerp(from, from, 0.7), from);
    }

    TEST(QuatdTest, VisitPropertiesVisitsXYZWInOrder) {
        Quatd q{1.0, 2.0, 3.0, 4.0};
        StepVisitor<double> visitor;
        EXPECT_TRUE(q.VisitProperties(visitor));
        ASSERT_EQ(visitor.names.size(), 4u);
        EXPECT_EQ(visitor.names[0], "x");
        EXPECT_EQ(visitor.names[3], "w");
        EXPECT_EQ(q, Quatd(2.0, 3.0, 4.0, 5.0));
    }

    TEST(QuatdTest, XmlRoundTrip) {
        const Quatd original = Quatd::FromAxisAngle(Vec3d(1.0, 2.0, 3.0), 0.75);
        const auto loaded = RoundTripThroughXml(original);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(*loaded, original);
    }

    TEST(QuatdTest, EulerAppliesRollThenPitchThenYaw) {
        const Vec3d angles{0.3, -1.1, 0.7};
        const Quatd expected = Quatd::FromAxisAngle(kAxisY, angles.y) * Quatd::FromAxisAngle(kAxisX, angles.x) * Quatd::FromAxisAngle(kAxisZ, angles.z);
        ExpectQuatdNear(Quatd::FromEuler(angles), expected);
        // Roll turns X to Y, pitch turns that to Z, yaw turns that to X
        ExpectVecNear(Quatd::FromEuler({kHalfPi, kHalfPi, kHalfPi}).Rotate(kAxisX), kAxisX);
    }

    TEST(QuatdTest, EulerAnglesRoundTrip) {
        for (const Vec3d& angles : {Vec3d{}, Vec3d{0.3, -1.1, 0.7}, Vec3d{-1.2, 3.0, -2.9}, Vec3d{1.5, 0.4, 2.0}, Vec3d{0.0, kHalfPi, 0.0}}) {
            ExpectVecNear(Quatd::FromEuler(angles).ToEuler(), angles);
        }
    }

    TEST(QuatdTest, EulerAnglesOfAPitchPastTheVerticalNameTheSameRotation) {
        const Quatd q = Quatd::FromEuler({2.5, 0.4, 0.3});
        const Vec3d angles = q.ToEuler();
        EXPECT_LE(std::abs(angles.x), kHalfPi);
        ExpectSameRotation(Quatd::FromEuler(angles), q);
        ExpectSameRotation(Quatd::FromEuler(Negated(q).ToEuler()), q);
    }

    TEST(QuatdTest, EulerAtThePoleGivesTheWholeTurnToYaw) {
        for (const double pitch : {kHalfPi, -kHalfPi}) {
            const Quatd q = Quatd::FromEuler({pitch, 0.9, 0.4});
            const Vec3d angles = q.ToEuler();
            // Looking up, yaw and roll subtract; looking down, they add
            ExpectVecNear(angles, {pitch, pitch > 0.0 ? 0.5 : 1.3, 0.0});
            EXPECT_EQ(angles.z, 0.0);
            ExpectSameRotation(Quatd::FromEuler(angles), q);
        }
    }

    TEST(QuatdTest, EulerAnglesNextToThePoleKeepTheRotation) {
        for (const double distance : {1e-2, 1e-3, 1e-10, 1e-6}) {
            for (const double pitch : {kHalfPi - distance, distance - kHalfPi}) {
                const Quatd q = Quatd::FromEuler({pitch, -2.0, 1.0});
                ExpectSameRotation(Quatd::FromEuler(q.ToEuler()), q);
            }
        }
    }

    TEST(QuatdTest, LerpGivesBackItsEndsAndSlerpsBetween) {
        const Quatd from = Quatd::FromAxisAngle(kAxisY, 0.2);
        // The far twin of the target, which `Slerp` would negate
        const Quatd to = Negated(Quatd::FromAxisAngle(kAxisY, 1.2));
        EXPECT_EQ(Lerp(from, to, 0.0), from);
        EXPECT_EQ(Lerp(from, to, 1.0), to);
        ExpectQuatdNear(Lerp(from, to, 0.5), Quatd::FromAxisAngle(kAxisY, 0.7));
        // An overshooting ease goes past the target
        ExpectQuatdNear(Lerp(from, to, 1.1), Quatd::FromAxisAngle(kAxisY, 1.3));
    }

    TEST(QuatdTest, WideningFromFloatIsExactAndNarrowingGivesItBack) {
        const Quat f = Quat::FromAxisAngle(Vec3(1.0f, 2.0f, 3.0f), 0.9f);
        const Quatd d{f};
        EXPECT_EQ(d.x, static_cast<double>(f.x));
        EXPECT_EQ(d.w, static_cast<double>(f.w));
        EXPECT_EQ(d.ToFloat(), f);
    }

    TEST(QuatdTest, NarrowingRounds) {
        const Quat f = Quatd(1.0 + 1e-12, 16777217.0, 0.1, 0.0).ToFloat();
        EXPECT_EQ(f, Quat(1.0f, 16777216.0f, 0.1f, 0.0f));
    }

    TEST(QuatdTest, AgreesWithTheFloatQuaternionToFloatPrecision) {
        const Quatd d = Quatd::FromEuler({0.3, -1.1, 0.7}) * Quatd::FromAxisAngle(Vec3d(1.0, 2.0, 3.0), 0.75);
        const Quat f = Quat::FromEuler({0.3f, -1.1f, 0.7f}) * Quat::FromAxisAngle(Vec3(1.0f, 2.0f, 3.0f), 0.75f);
        EXPECT_NEAR(d.x, f.x, 1e-5);
        EXPECT_NEAR(d.y, f.y, 1e-5);
        EXPECT_NEAR(d.z, f.z, 1e-5);
        EXPECT_NEAR(d.w, f.w, 1e-5);
        const Vec3d euler = d.ToEuler();
        const Vec3 eulerF = f.ToEuler();
        EXPECT_NEAR(euler.x, eulerF.x, 1e-5);
        EXPECT_NEAR(euler.y, eulerF.y, 1e-5);
        EXPECT_NEAR(euler.z, eulerF.z, 1e-5);
        const Quatd slerped = Slerp(Quatd::Identity(), d, 0.4);
        const Quat slerpedF = Slerp(Quat::Identity(), f, 0.4f);
        EXPECT_NEAR(slerped.x, slerpedF.x, 1e-5);
        EXPECT_NEAR(slerped.w, slerpedF.w, 1e-5);
    }

    TEST(QuatdTest, ToMat4AgreesWithTheFloatMatrix) {
        const Quatd d = Quatd::FromAxisAngle(Vec3d(1.0, -2.0, 0.5), 1.1);
        const Mat4 f = Quat::FromAxisAngle(Vec3(1.0f, -2.0f, 0.5f), 1.1f).ToMat4();
        const Mat4d m = d.ToMat4();
        for (size_t row = 0; row < Mat4d::kDimension; ++row) {
            for (size_t column = 0; column < Mat4d::kDimension; ++column) {
                EXPECT_NEAR(m(row, column), static_cast<double>(f(row, column)), 1e-5) << row << "," << column;
            }
        }
    }

    TEST(QuatdTest, SlerpOfVeryCloseQuaternionsKeepsTheAngleBeyondFloat) {
        // 1e-7 rad apart: a float quaternion cannot tell the two ends apart, the double one halves the angle
        const Quatd from = Quatd::FromAxisAngle(kAxisZ, 0.5);
        const Quatd to = Quatd::FromAxisAngle(kAxisZ, 0.5 + 1e-7);
        const Quatd middle = Slerp(from, to, 0.5);
        ExpectQuatdNear(middle, Quatd::FromAxisAngle(kAxisZ, 0.5 + 5e-8), 1e-15);
        EXPECT_NEAR(Dot(middle, middle), 1.0, kTolerance);
    }

    TEST(QuatdTest, SlerpIsContinuousAcrossTheLinearThreshold) {
        // The linear branch ends at an angle of about 2.83e-5 rad (dot 1 - 1e-10): one step lies below it, one above,
        // and both give the same rotation to the precision of the double type
        const Quatd from = Quatd::Identity();
        for (const double angle : {2.0e-5, 3.5e-5}) {
            const Quatd to = Quatd::FromAxisAngle(kAxisX, angle);
            ExpectQuatdNear(Slerp(from, to, 0.3), Quatd::FromAxisAngle(kAxisX, angle * 0.3), 1e-14);
        }
    }

    TEST(QuatdTest, EulerAnglesRoundTripTighterThanAFloatCan) {
        for (const Vec3d& angles : {Vec3d{0.3, -1.1, 0.7}, Vec3d{-1.2, 3.0, -2.9}, Vec3d{1.5, 0.4, 2.0}}) {
            ExpectVecNear(Quatd::FromEuler(angles).ToEuler(), angles, 1e-13);
        }
    }

    TEST(QuatdTest, SerializeWritesXYZW) {
        XmlSerializer serializer;
        ASSERT_TRUE(serializer.BeginObject("value"));
        Quatd(0.5, -0.5, 0.25, 0.75).Serialize(serializer);
        serializer.EndObject();
        const String text = serializer.SaveToString();
        EXPECT_NE(text.find("x=\"0.5\""), String::npos);
        EXPECT_NE(text.find("y=\"-0.5\""), String::npos);
        EXPECT_NE(text.find("z=\"0.25\""), String::npos);
        EXPECT_NE(text.find("w=\"0.75\""), String::npos);
    }

    TEST(QuatdTest, XmlRoundTripIsBitExactForWhatAFloatCannotHold) {
        const Quatd original{0.1 + 1e-12, 1e-17, 1e300, 1.0 + 1e-15};
        const auto loaded = RoundTripThroughXml(original);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(*loaded, original);
    }

}  // namespace BECore::Tests
