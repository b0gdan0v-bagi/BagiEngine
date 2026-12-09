#include <BECore/UI/UIContrast.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr Color Black{0, 0, 0, 255};
        constexpr Color White{255, 255, 255, 255};
        constexpr float kTolerance = 0.01f;

    }  // namespace

    TEST(UIContrastTest, BlackOnWhiteIsTheWidestRatioAndTheSameColourTheNarrowest) {
        EXPECT_NEAR(WcagContrastRatio(Black, White), 21.0f, kTolerance);
        EXPECT_NEAR(WcagContrastRatio(White, White), 1.0f, kTolerance);
        EXPECT_NEAR(WcagContrastRatio(Color{40, 90, 160, 255}, Color{40, 90, 160, 255}), 1.0f, kTolerance);
    }

    TEST(UIContrastTest, TheLuminanceOfBlackAndWhiteAreTheEnds) {
        EXPECT_NEAR(RelativeLuminance(Black), 0.0f, 0.0001f);
        EXPECT_NEAR(RelativeLuminance(White), 1.0f, 0.0001f);
        EXPECT_NEAR(RelativeLuminance(Color{255, 0, 0, 255}), 0.2126f, 0.0001f);
    }

    TEST(UIContrastTest, TheWellKnownBoundaryOfTheAaRatio) {
        EXPECT_NEAR(WcagContrastRatio(White, Color{0x76, 0x76, 0x76, 255}), 4.54f, kTolerance);
        EXPECT_NEAR(WcagContrastRatio(White, Color{0x77, 0x77, 0x77, 255}), 4.48f, kTolerance);
        EXPECT_GE(WcagContrastRatio(White, Color{0x76, 0x76, 0x76, 255}), kWcagAa);
        EXPECT_LT(WcagContrastRatio(White, Color{0x77, 0x77, 0x77, 255}), kWcagAa);
    }

    TEST(UIContrastTest, TheOrderOfTheTwoColoursDoesNotMatter) {
        const Color text{200, 220, 255, 255};
        const Color plate{30, 36, 60, 255};

        EXPECT_FLOAT_EQ(WcagContrastRatio(text, plate), WcagContrastRatio(plate, text));
    }

    TEST(UIContrastTest, ATextWithAlphaIsCompositedOnItsPlate) {
        const Color gray{128, 128, 128, 255};
        const Color halfWhite{255, 255, 255, 128};

        // White at 128/255 on black is a gray of 128
        EXPECT_NEAR(WcagContrastRatio(halfWhite, Black), WcagContrastRatio(gray, Black), kTolerance);
        // and on white it stays white
        EXPECT_NEAR(WcagContrastRatio(halfWhite, White), 1.0f, kTolerance);
        EXPECT_NEAR(WcagContrastRatio(Color{255, 255, 255, 0}, Black), 1.0f, kTolerance);
    }

    TEST(UIContrastTest, APlateWithAlphaIsCompositedOnBlack) {
        const Color halfWhitePlate{255, 255, 255, 128};
        const Color gray{128, 128, 128, 255};

        EXPECT_NEAR(WcagContrastRatio(White, halfWhitePlate), WcagContrastRatio(White, gray), kTolerance);
        EXPECT_NEAR(WcagContrastRatio(White, Color{255, 255, 255, 0}), 21.0f, kTolerance);
    }

}  // namespace BECore::Tests
