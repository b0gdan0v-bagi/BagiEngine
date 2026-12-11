#include <Common/Printers.h>
#include <Widgets/ImGuiSoftKeyboard.h>
#include <imgui.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        constexpr float kMargin = 10.0f;
        constexpr float kWindowTop = 100.0f;
        constexpr float kWindowBottom = 400.0f;

        ImGuiPlatformImeData ImeDataAt(float x, float y, float lineHeight) {
            ImGuiPlatformImeData data;
            data.WantVisible = true;
            data.WantTextInput = true;
            data.InputPos = ImVec2(x, y);
            data.InputLineHeight = lineHeight;
            return data;
        }

    }  // namespace

    TEST(ImGuiSoftKeyboardTest, TheRequestIsTheFieldsLineInWindowUnits) {
        const TextInputRequest request = TextInputRequestOf(ImeDataAt(250.0f, 340.0f, 18.0f), Vec2(0.0f, 0.0f));
        EXPECT_FLOAT_EQ(request.area.x, 250.0f);
        EXPECT_FLOAT_EQ(request.area.y, 340.0f);
        EXPECT_FLOAT_EQ(request.area.h, 18.0f);
        EXPECT_GT(request.area.w, 0.0f);
        EXPECT_FALSE(request.digitsOnly);
    }

    TEST(ImGuiSoftKeyboardTest, ARequestIsRelativeToTheViewportThatHoldsTheField) {
        const TextInputRequest request = TextInputRequestOf(ImeDataAt(1250.0f, 340.0f, 18.0f), Vec2(1000.0f, 40.0f));
        EXPECT_FLOAT_EQ(request.area.x, 250.0f);
        EXPECT_FLOAT_EQ(request.area.y, 300.0f);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldThatStartsTypingStartsTheKeyboardWhateverTheGameDoes) {
        for (const bool game : {false, true}) {
            for (const bool changed : {false, true}) {
                EXPECT_EQ(DecideTextInput(false, true, game, changed), SoftKeyboardAction::Start);
            }
        }
    }

    TEST(ImGuiSoftKeyboardTest, TheSameFieldMovesOnlyWhenItsRequestChanged) {
        EXPECT_EQ(DecideTextInput(true, true, false, true), SoftKeyboardAction::Move);
        EXPECT_EQ(DecideTextInput(true, true, false, false), SoftKeyboardAction::None);
        EXPECT_EQ(DecideTextInput(true, true, true, false), SoftKeyboardAction::None);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldLettingGoStopsTheKeyboardUnlessAGameFieldHoldsIt) {
        EXPECT_EQ(DecideTextInput(true, false, false, false), SoftKeyboardAction::Stop);
        EXPECT_EQ(DecideTextInput(true, false, false, true), SoftKeyboardAction::Stop);
        EXPECT_EQ(DecideTextInput(true, false, true, false), SoftKeyboardAction::None);
        EXPECT_EQ(DecideTextInput(true, false, true, true), SoftKeyboardAction::None);
    }

    TEST(ImGuiSoftKeyboardTest, NothingTypingBeforeOrNowDoesNothing) {
        for (const bool game : {false, true}) {
            for (const bool changed : {false, true}) {
                EXPECT_EQ(DecideTextInput(false, false, game, changed), SoftKeyboardAction::None);
            }
        }
    }

    TEST(ImGuiSoftKeyboardTest, TheInsetIsTheCoveredBottomOfTheCanvasInWindowUnits) {
        // A canvas of 400 CSS pixels shows a window of 800 units: one pixel is two units
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 400.0f, 400.0f, 800.0f), 600.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 400.0f, 800.0f, 800.0f), 300.0f);
    }

    TEST(ImGuiSoftKeyboardTest, NoKeyboardMeansNoInset) {
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 700.0f, 400.0f, 800.0f), 0.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 900.0f, 400.0f, 800.0f), 0.0f);
    }

    TEST(ImGuiSoftKeyboardTest, ADegenerateCanvasOrWindowHasNoInset) {
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 400.0f, 0.0f, 800.0f), 0.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 400.0f, 400.0f, 0.0f), 0.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 400.0f, -400.0f, 800.0f), 0.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(kNaN, 400.0f, 400.0f, 800.0f), 0.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, kInfinity, 400.0f, 800.0f), 0.0f);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldInsideTheWindowIsNotScrolled) {
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(200.0f, 220.0f, kWindowTop, kWindowBottom, kMargin), 0.0f);
        // On the edge of the margin still inside
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(kWindowTop + kMargin, 200.0f, kWindowTop, kWindowBottom, kMargin), 0.0f);
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(300.0f, kWindowBottom - kMargin, kWindowTop, kWindowBottom, kMargin), 0.0f);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldBelowScrollsDownToTheMargin) {
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(450.0f, 470.0f, kWindowTop, kWindowBottom, kMargin), 80.0f);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldAboveScrollsUpToTheMargin) {
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(60.0f, 80.0f, kWindowTop, kWindowBottom, kMargin), -50.0f);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldTallerThanTheWindowKeepsItsTopEdge) {
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(150.0f, 700.0f, kWindowTop, kWindowBottom, kMargin), 40.0f);
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(50.0f, 700.0f, kWindowTop, kWindowBottom, kMargin), -60.0f);
    }

    TEST(ImGuiSoftKeyboardTest, ANonFiniteRectScrollsNothing) {
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(kNaN, 220.0f, kWindowTop, kWindowBottom, kMargin), 0.0f);
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(200.0f, kInfinity, kWindowTop, kWindowBottom, kMargin), 0.0f);
    }

}  // namespace BECore::Tests
