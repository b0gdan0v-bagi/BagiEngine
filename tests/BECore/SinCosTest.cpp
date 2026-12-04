#include <BECore/Math/SinCos.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    namespace {
        /// Two neighbouring floats under 1
        constexpr float kTolerance = std::numeric_limits<float>::epsilon();

        void ExpectAsTheLibrary(float radians) {
            const SinCos made = MakeSinCos(radians);
            ASSERT_NEAR(made.sine, std::sin(static_cast<double>(radians)), kTolerance) << radians;
            ASSERT_NEAR(made.cosine, std::cos(static_cast<double>(radians)), kTolerance) << radians;
        }
    }  // namespace

    TEST(SinCosTest, AgreesWithTheLibraryOverManyTurnsBothWays) {
        constexpr int kSteps = 200000;
        constexpr float kStep = 0.00137f;
        for (int step = -kSteps; step <= kSteps; ++step) {
            ASSERT_NO_FATAL_FAILURE(ExpectAsTheLibrary(static_cast<float>(step) * kStep));
        }
    }

    TEST(SinCosTest, AgreesAroundTheQuarterTurnsAndFarOut) {
        for (int quarter = -9; quarter <= 9; ++quarter) {
            const float angle = static_cast<float>(quarter) * std::numbers::pi_v<float> / 4.0f;
            ASSERT_NO_FATAL_FAILURE(ExpectAsTheLibrary(std::nextafter(angle, -100.0f)));
            ASSERT_NO_FATAL_FAILURE(ExpectAsTheLibrary(angle));
            ASSERT_NO_FATAL_FAILURE(ExpectAsTheLibrary(std::nextafter(angle, 100.0f)));
        }
        for (const float far : {99999.0f, 100000.0f, 1.0e6f, -3.0e7f}) {
            ASSERT_NO_FATAL_FAILURE(ExpectAsTheLibrary(far));
        }
    }

    TEST(SinCosTest, NoTurnIsExactAndNoNumberStaysNone) {
        EXPECT_EQ(MakeSinCos(0.0f).sine, 0.0f);
        EXPECT_EQ(MakeSinCos(0.0f).cosine, 1.0f);
        EXPECT_TRUE(std::isnan(MakeSinCos(std::numeric_limits<float>::quiet_NaN()).sine));
        EXPECT_TRUE(std::isnan(MakeSinCos(std::numeric_limits<float>::infinity()).cosine));
    }

}  // namespace BECore::Tests
