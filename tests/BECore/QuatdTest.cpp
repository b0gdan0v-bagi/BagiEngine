#include <BECore/Animation/Lerp.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Quatd.h>
#include <Common/MathTestSupport.h>
#include <gtest/gtest.h>
#include <type_traits>

namespace BECore::Tests {

    static_assert(Tweenable<Quatd>);
    static_assert(!std::is_convertible_v<Quat, Quatd> && !std::is_convertible_v<Quatd, Quat>);
    static_assert(std::is_constructible_v<Quatd, Quat>);
    static_assert(Quatd{} == Quatd::Identity());
    static_assert(Quatd::Identity().Rotate(Vec3d(1.0, 2.0, 3.0)) == Vec3d(1.0, 2.0, 3.0));
    static_assert(Conjugate(Quatd(1.0, 2.0, 3.0, 4.0)) == Quatd(-1.0, -2.0, -3.0, 4.0));

    namespace {

        constexpr double kTolerance = kDefaultTolerance<double>;

        constexpr Vec3d kAxisX{1.0, 0.0, 0.0};
        constexpr Vec3d kAxisZ{0.0, 0.0, 1.0};

    }  // namespace

    TEST(QuatdTest, CompileTimeChecks) {}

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
        ExpectQuatNear(middle, Quatd::FromAxisAngle(kAxisZ, 0.5 + 5e-8), 1e-15);
        EXPECT_NEAR(Dot(middle, middle), 1.0, kTolerance);
    }

    TEST(QuatdTest, SlerpIsContinuousAcrossTheLinearThreshold) {
        // The linear branch ends at an angle of about 2.83e-5 rad (dot 1 - 1e-10): one step lies below it, one above,
        // and both give the same rotation to the precision of the double type
        const Quatd from = Quatd::Identity();
        for (const double angle : {2.0e-5, 3.5e-5}) {
            const Quatd to = Quatd::FromAxisAngle(kAxisX, angle);
            ExpectQuatNear(Slerp(from, to, 0.3), Quatd::FromAxisAngle(kAxisX, angle * 0.3), 1e-14);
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

}  // namespace BECore::Tests
