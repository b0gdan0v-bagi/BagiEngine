#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UICounterComponent.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UIVars.h>
#include <Common/FrameLoopHarness.h>
#include <Common/Printers.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // "Gold" lists its counter before the text, "Gems" after it
        constexpr const char* kCounterXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Gold" x="10" y="10" width="300" height="40">
            <components><component type="UICounterComponent" bind="gold" duration="1"/><component type="UITextComponent" text="authored" textColor="11,0,0,255"/></components>
          </element>
          <element type="UIElement" name="Gems" x="10" y="60" width="300" height="40">
            <components><component type="UITextComponent" text="authored" textColor="12,0,0,255"/><component type="UICounterComponent" bind="gems" duration="1"/></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr unsigned char kGoldText = 11;
        constexpr unsigned char kGemsText = 12;
        constexpr float kStep = 0.25f;  // a quarter of the roll, exact in binary

    }  // namespace

    class UICounterTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            CoreManager::GetTime().Reset();
            ASSERT_NO_FATAL_FAILURE(LoadScene(kCounterXml));
            ASSERT_TRUE(_canvas);
        }

        void TearDown() override {
            CoreManager::GetTime().Reset();
            UISceneFixture::TearDown();
        }

        static void Set(PoolString name, StringView value) {
            CoreManager::GetUIVars().Set(name, value);
        }

        /// A frame @p seconds of game time after the last one
        void Frame(float seconds = 0.0f) {
            CoreManager::GetTime().Advance(seconds);
            Draw();
        }

        /// Frames until a roll of one second is over
        void FinishRoll() {
            for (int i = 0; i < 5; ++i) {
                Frame(kStep);
            }
        }

        [[nodiscard]] String Shown(const char* name) const {
            const StringView text = ComponentOf<UITextComponent>(name).GetDisplayText(El(name));
            return {text.data(), text.size()};
        }

        [[nodiscard]] double Number(const char* name) const {
            return std::atof(Shown(name).c_str());
        }

        /// One per glyph of the text drawn in this colour
        [[nodiscard]] size_t Glyphs(unsigned char red) const {
            return static_cast<size_t>(std::count_if(_renderer->calls.begin(), _renderer->calls.end(), [red](const DrawCall& call) { return call.color.r == red; }));
        }
    };

    TEST_F(UICounterTest, TheFirstNumberShowsAtOnceAndANewOneRollsUpAndDownToItsExactText) {
        Set("gold"_intern, "100");
        Frame();
        EXPECT_EQ(Shown("Gold"), "100");

        Set("gold"_intern, "200");
        Frame(kStep);
        EXPECT_EQ(Shown("Gold"), "100") << "the roll starts in the frame that sees the new number";
        Frame(kStep);
        const double quarter = Number("Gold");
        EXPECT_GT(quarter, 100.0);
        EXPECT_LT(quarter, 200.0);
        EXPECT_EQ(Shown("Gold").find('.'), String::npos);
        Frame(kStep);
        EXPECT_GT(Number("Gold"), quarter);
        FinishRoll();
        EXPECT_EQ(Shown("Gold"), "200");
        EXPECT_FALSE(ComponentOf<UICounterComponent>("Gold").IsRolling());

        Set("gold"_intern, "-100");
        Frame();
        Frame(kStep);
        EXPECT_LT(Number("Gold"), 200.0);
        EXPECT_GT(Number("Gold"), -100.0);
        FinishRoll();
        EXPECT_EQ(Shown("Gold"), "-100");
    }

    TEST_F(UICounterTest, ANewNumberMidRollGoesOnFromWhatIsShown) {
        Set("gold"_intern, "0");
        Frame();
        Set("gold"_intern, "1000");
        Frame();
        Frame(kStep);
        const double shown = Number("Gold");
        ASSERT_GT(shown, 0.0);

        Set("gold"_intern, "0");
        Frame();
        EXPECT_EQ(Number("Gold"), shown);
        Frame(kStep);
        EXPECT_LT(Number("Gold"), shown);
    }

    TEST_F(UICounterTest, ARollHasTheDecimalsOfTheTargetAndEndsOnItsText) {
        Set("gold"_intern, "1");
        Frame();
        Set("gold"_intern, "2.50");
        Frame();
        Frame(kStep);
        const String rolling = Shown("Gold");
        ASSERT_NE(rolling.find('.'), String::npos);
        EXPECT_EQ(rolling.size() - rolling.find('.') - 1, 2u) << rolling.c_str();
        FinishRoll();
        EXPECT_EQ(Shown("Gold"), "2.50");

        // A float would round it
        Set("gold"_intern, "123456789012");
        Frame();
        FinishRoll();
        Set("gold"_intern, "123456789013");
        Frame();
        EXPECT_EQ(Shown("Gold"), "123456789012");
    }

    TEST_F(UICounterTest, WhatIsNoNumberShowsAsItIsAndTheNumberAfterItAtOnce) {
        Frame();
        EXPECT_EQ(Shown("Gold"), "") << "nobody set the variable";

        Set("gold"_intern, "5");
        Frame(kStep);
        EXPECT_EQ(Shown("Gold"), "5");

        Set("gold"_intern, "MAX");
        Frame(kStep);
        EXPECT_EQ(Shown("Gold"), "MAX");
        EXPECT_FALSE(ComponentOf<UICounterComponent>("Gold").IsRolling());

        Set("gold"_intern, "900");
        Frame(kStep);
        EXPECT_EQ(Shown("Gold"), "900");

        ComponentOf<UICounterComponent>("Gold").duration = 0.0f;
        Set("gold"_intern, "7");
        Frame(kStep);
        EXPECT_EQ(Shown("Gold"), "7") << "a counter with no duration";

        ComponentOf<UICounterComponent>("Gold").bind = {};
        Frame();
        EXPECT_EQ(Shown("Gold"), "authored") << "no variable, no counter";
    }

    TEST_F(UICounterTest, TheTextDrawnIsTheCountersWhicheverComesFirst) {
        ComponentOf<UICounterComponent>("Gold").duration = 0.0f;
        ComponentOf<UICounterComponent>("Gems").duration = 0.0f;
        Set("gold"_intern, "1");
        Set("gems"_intern, "1");
        Frame();
        EXPECT_EQ(Glyphs(kGoldText), 1u);
        EXPECT_EQ(Glyphs(kGemsText), 1u);

        Set("gold"_intern, "12345");
        Set("gems"_intern, "12345");
        Frame();
        EXPECT_EQ(Glyphs(kGoldText), 5u);
        EXPECT_EQ(Glyphs(kGemsText), 5u);
    }

    TEST_F(UICounterTest, AHiddenCounterRollsWhenItIsShownAgain) {
        Set("gold"_intern, "0");
        Frame();
        _canvas->SetElementVisible("Gold"_intern, false);
        Set("gold"_intern, "1000");
        Frame(kStep);
        EXPECT_EQ(Shown("Gold"), "0") << "a read of a hidden counter starts no roll";
        FinishRoll();

        _canvas->SetElementVisible("Gold"_intern, true);
        Frame();
        Frame(kStep);
        EXPECT_GT(Number("Gold"), 0.0);
        EXPECT_LT(Number("Gold"), 1000.0);
    }

    TEST_F(UICounterTest, TheLoopIsAskedForFramesWhileTheNumberRollsAndSleepsAfter) {
        FrameLoopHarness loop(kCounterXml);
        loop.SetDraw([this] {
            _renderer->ClearCalls();
            CoreManager::GetSceneManager().DrawAll();
        });
        Set("gold"_intern, "0");
        ASSERT_TRUE(loop.Settle());

        loop.RunAfterNextUpdate([] { Set("gold"_intern, "1000"); });
        CoreManager::GetFrameDemand().Request();
        ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
        constexpr double kRollSeconds = 1.0;
        const int rollFrames = static_cast<int>(kRollSeconds / FrameLoopHarness::kFrameSeconds);
        EXPECT_GE(loop.Run(kRollSeconds * 3.0), rollFrames);
        EXPECT_EQ(loop.Run(kRollSeconds * 3.0), 0);
    }

}  // namespace BECore::Tests
