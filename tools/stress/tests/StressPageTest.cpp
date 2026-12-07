#include <Stress/StressPage.h>
#include <gtest/gtest.h>

namespace BECore::Stress::Tests {

    TEST(StressPageTest, TheStressParametersOfAnAddressAreItsFlags) {
        const Vector<String> expected = {"--stress-scene=ui", "--stress-ramp", "--stress-measure=frame"};
        EXPECT_EQ(StressArgumentsOfQuery("?stress-scene=ui&stress-ramp&stress-measure=frame"), expected);
        EXPECT_EQ(StressArgumentsOfQuery("stress-scene=ui&stress-ramp&stress-measure=frame"), expected);
    }

    TEST(StressPageTest, NoOtherParameterOfAnAddressReachesTheProgram) {
        const Vector<String> expected = {"--stress-count=5"};
        EXPECT_EQ(StressArgumentsOfQuery("?editor&--editor&fullscreen=0&--stress-ramp&&stress-count=5&controlToken=abc&x=stress-ramp"), expected);
    }

    TEST(StressPageTest, AnAddressWithoutAQueryAsksForNothing) {
        EXPECT_TRUE(StressArgumentsOfQuery("").empty());
        EXPECT_TRUE(StressArgumentsOfQuery("?").empty());
    }

}  // namespace BECore::Stress::Tests
