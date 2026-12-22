#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UITransitionComponent.h>
#include <BECore/UI/UIWindowLayer.h>
#include <BECore/UI/UIWindows.h>
#include <Common/Printers.h>
#include <Common/UIInputEvents.h>
#include <Common/UILayoutMatrix.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // A HUD button and a scroll view under the layer, a button over it. The windows `shop` and `reward` overlap in the middle, `secret` is authored hidden
        constexpr const char* kWindowsXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize" useSafeArea="true">
        <elements>
          <element type="UIElement" name="Menu" x="10" y="10" width="120" height="50" color="1,1,1,255">
            <components><component type="UIInputClicker" action="Menu"/></components>
          </element>
          <element type="UIScrollView" name="Feed" x="10" y="100" width="150" height="200">
            <children><element type="UIElement" name="Long" width="100%" height="900" color="2,2,2,255"/></children>
          </element>
          <element type="UIWindowLayer" name="Windows" anchor="Stretch" dimColor="0,0,0,160" dimFade="0.2">
            <children>
              <element type="UIPanel" name="shop" anchor="Center" width="400" height="300" color="100,0,0,255">
                <children>
                  <element type="UIElement" name="Buy" x="20" y="20" width="200" height="50" color="3,3,3,255">
                    <components><component type="UIInputClicker" action="Buy"/></components>
                  </element>
                  <element type="UIElement" name="Name" x="20" y="80" width="200" height="50" fontSize="20">
                    <components><component type="UIInputClicker"/><component type="UITextFieldComponent" bind="playerName"/></components>
                  </element>
                  <element type="UIElement" name="Volume" x="20" y="140" width="200" height="40">
                    <components>
                      <component type="UIInputClicker" stateLook="false"/>
                      <component type="UISliderComponent" bind="volume" action="Volume" minValue="0" maxValue="10"/>
                    </components>
                  </element>
                  <element type="UIDropdown" name="Pick" bind="pick" action="Pick" x="20" y="200" width="200" height="40" optionHeight="40">
                    <children>
                      <element type="UIElement" name="One"><components><component type="UIInputClicker" value="one"/></components></element>
                    </children>
                  </element>
                </children>
                <components><component type="UITransitionComponent" duration="0.2"/></components>
              </element>
              <element type="UIPanel" name="reward" anchor="Center" width="300" height="200" color="0,100,0,255">
                <children>
                  <element type="UIElement" name="Take" x="20" y="20" width="200" height="50" color="4,4,4,255">
                    <components><component type="UIInputClicker" action="Take"/></components>
                  </element>
                </children>
                <components><component type="UITransitionComponent" duration="0.2"/></components>
              </element>
              <element type="UIPanel" name="secret" anchor="Center" width="200" height="100" color="0,0,100,255" visible="false"/>
            </children>
          </element>
          <element type="UIElement" name="Later" anchor="BottomRight" x="-10" y="-10" width="120" height="50" color="5,5,5,255">
            <components><component type="UIInputClicker" action="Later"/></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        // Windows that fit every shape of the size matrix, with nothing to press in them
        constexpr const char* kFittingXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" useSafeArea="true">
        <elements>
          <element type="UIWindowLayer" name="Windows" anchor="Stretch">
            <children>
              <element type="UIPanel" name="shop" anchor="Center" width="80%" height="60%" color="100,0,0,255"/>
              <element type="UIPanel" name="reward" anchor="Center" width="50%" height="40%" color="0,100,0,255"/>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        // Two canvases with a layer each, `Upper` drawn over `Lower`
        constexpr const char* kTwoCanvasesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Lower" layer="10"><components>
      <component type="UICanvasComponent" space="Screen">
        <elements>
          <element type="UIWindowLayer" name="Windows" anchor="Stretch">
            <children>
              <element type="UIPanel" name="shop" anchor="Center" width="200" height="100"/>
              <element type="UIPanel" name="reward" anchor="Center" width="200" height="100"/>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
    <node name="Upper" layer="20"><components>
      <component type="UICanvasComponent" space="Screen">
        <elements>
          <element type="UIWindowLayer" name="Alerts" anchor="Stretch">
            <children><element type="UIPanel" name="alert" anchor="Center" width="200" height="100"/></children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        const PoolString kShop = "shop"_intern;
        const PoolString kReward = "reward"_intern;
        const PoolString kAlert = "alert"_intern;

        constexpr double kStep = 0.05;
        constexpr double kPastTransition = 0.3;

    }  // namespace

    class UIWindowLayerTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            CoreManager::GetUIWindows().Clear();
            CoreManager::GetTime().Reset();
            ASSERT_NO_FATAL_FAILURE(LoadScene(kWindowsXml));
            Draw();
        }

        void TearDown() override {
            CoreManager::GetUIInput().GetTextInput().Blur();
            CoreManager::GetUIWindows().Clear();
            CoreManager::GetPlaySession().Reset();
            CoreManager::GetTime().Reset();
            UISceneFixture::TearDown();
        }

        static UIWindows& Windows() {
            return CoreManager::GetUIWindows();
        }

        /// Draws frames until @p seconds of game time passed
        void Run(double seconds) {
            for (double passed = 0.0; passed < seconds; passed += kStep) {
                CoreManager::GetTime().Advance(kStep);
                Draw();
            }
        }

        /// Opens @p window and draws until it is there
        void Show(PoolString window) {
            Windows().Open(window);
            Draw();
            Run(kPastTransition);
        }

        void Close(PoolString window) {
            Windows().Close(window);
            Draw();
        }

        UIWindowLayer& Layer() {
            return Get<UIWindowLayer>("Windows");
        }

        const UIElement* HitAt(float x, float y) {
            return _canvas->GetLayout().HitTest(x, y);
        }

        static Vec2 CentreOf(const UIElement& element) {
            return {element.rect.x + element.rect.w * 0.5f, element.rect.y + element.rect.h * 0.5f};
        }

        /// A left click in the middle of @p name, at the place the last layout gave it
        void ClickOn(const char* name) {
            const Vec2 at = CentreOf(El(name));
            CoreManager::GetUIInput().DispatchMouseButtonDown(Button(at.x, at.y, true));
            CoreManager::GetUIInput().DispatchMouseButtonUp(Button(at.x, at.y, false));
        }

        /// Where the fill of `color.r` == @p red is among the draws of the last frame, -1 when it was not drawn. The windows of the case differ in their red and green
        int DrawnAt(uint8_t red, uint8_t green = 0) const {
            for (size_t i = 0; i < _renderer->calls.size(); ++i) {
                const Color& color = _renderer->calls[i].color;
                if (color.r == red && color.g == green && color.b == 0) {
                    return static_cast<int>(i);
                }
            }
            return -1;
        }

        /// Draws one frame with `calls` emptied first, so that they are of that frame alone
        void DrawAfresh() {
            _renderer->calls.clear();
            Draw();
        }
    };

    TEST_F(UIWindowLayerTest, AClosedWindowHasNoRectAndNoDim) {
        EXPECT_TRUE(El("shop").rect.IsEmpty());
        EXPECT_TRUE(El("reward").rect.IsEmpty());
        ASSERT_TRUE(Layer().GetDim());
        EXPECT_TRUE(Layer().GetDim()->rect.IsEmpty());
        EXPECT_EQ(HitAt(400, 300), nullptr);
    }

    TEST_F(UIWindowLayerTest, DrawAndHitOrderFollowTheStackAlsoAfterARaise) {
        Show(kShop);
        Show(kReward);
        // (300, 240) is inside `Name` of the shop and inside `Take` of the reward
        EXPECT_EQ(HitAt(300, 240), &El("Take"));
        DrawAfresh();
        EXPECT_GE(DrawnAt(100), 0);
        EXPECT_GT(DrawnAt(0, 100), DrawnAt(100));

        Windows().Open(kShop);
        DrawAfresh();
        EXPECT_EQ(HitAt(300, 240), &El("Name"));
        EXPECT_GE(DrawnAt(0, 100), 0);
        EXPECT_GT(DrawnAt(100), DrawnAt(0, 100));
    }

    TEST_F(UIWindowLayerTest, TheOrderIsTheStackWhenSeveralChangeBetweenTwoFrames) {
        Show(kShop);
        Windows().Open(kReward);
        Windows().Open(kShop);
        Draw();
        Run(kPastTransition);
        EXPECT_EQ(HitAt(300, 240), &El("Name"));
    }

    TEST_F(UIWindowLayerTest, WhatIsUnderTheDimTakesNoClickAndNoWheel) {
        Show(kShop);
        Show(kReward);
        const ActionLog actions;
        const UIScrollView& feed = Get<UIScrollView>("Feed");

        ClickOn("Menu");
        ClickOn("Buy");  // (320, 195): above the reward, so the dim is what is there
        CoreManager::GetUIInput().DispatchMouseWheel(WheelTurn(80, 200, 0, -3));
        Run(kPastTransition);
        EXPECT_TRUE(actions.All().empty());
        EXPECT_EQ(feed.GetOffset(), 0.0f);

        ClickOn("Later");
        ASSERT_EQ(actions.All().size(), 1u) << "a later sibling of the layer is over the dim";
        EXPECT_EQ(actions.LastAction(), "Later"_intern);

        Close(kReward);
        Run(kPastTransition);
        ClickOn("Buy");
        ASSERT_EQ(actions.All().size(), 2u);
        EXPECT_EQ(actions.LastAction(), "Buy"_intern);

        Close(kShop);
        Run(kPastTransition);
        CoreManager::GetUIInput().DispatchMouseWheel(WheelTurn(80, 200, 0, -3));
        Run(kPastTransition);
        EXPECT_GT(feed.GetOffset(), 0.0f) << "with no window the view scrolls";
    }

    TEST_F(UIWindowLayerTest, ACoveredFieldLosesTheKeyboard) {
        Show(kShop);
        ClickOn("Name");
        ASSERT_TRUE(_canvas->GetTextFocus());

        Windows().Open(kReward);
        Draw();

        EXPECT_FALSE(_canvas->GetTextFocus());
        EXPECT_FALSE(CoreManager::GetUIInput().GetTextInput().HasFocus());
    }

    TEST_F(UIWindowLayerTest, ACoveredDropdownCloses) {
        Show(kShop);
        ClickOn("Pick");
        Draw();
        const UIDropdown& pick = Get<UIDropdown>("Pick");
        ASSERT_TRUE(pick.IsPopupOpen());

        Windows().Open(kReward);
        Draw();

        EXPECT_FALSE(pick.IsPopupOpen());
    }

    TEST_F(UIWindowLayerTest, ADropdownClosesWithItsWindowThatHasNoTransition) {
        El("shop").components.clear();
        _canvas->Invalidate();
        Show(kShop);
        ClickOn("Pick");
        Draw();
        const UIDropdown& pick = Get<UIDropdown>("Pick");
        ASSERT_TRUE(pick.IsPopupOpen());

        Close(kShop);

        EXPECT_FALSE(pick.IsPopupOpen());
    }

    TEST_F(UIWindowLayerTest, ACoveredSliderAndHoverLetGo) {
        Show(kShop);
        const ActionLog actions;
        const Rect slider = El("Volume").rect;
        const float y = slider.y + slider.h * 0.5f;
        CoreManager::GetUIInput().DispatchMouseButtonDown(Button(slider.x + slider.w * 0.25f, y, true));
        ASSERT_FALSE(actions.All().empty());
        const UIElement& held = El("Volume");
        ASSERT_TRUE(held.pressed);
        CoreManager::GetUIInput().DispatchMouseMotion(Motion(slider.x + slider.w * 0.25f, y, SDL_BUTTON_LMASK));
        ASSERT_TRUE(held.hovered);

        Windows().Open(kReward);
        Draw();
        const size_t heard = actions.All().size();
        CoreManager::GetUIInput().DispatchMouseMotion(Motion(slider.x + slider.w * 0.9f, y, SDL_BUTTON_LMASK));

        EXPECT_FALSE(held.pressed);
        EXPECT_FALSE(held.hovered);
        EXPECT_EQ(actions.All().size(), heard);
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(slider.x + slider.w * 0.9f, y, false));
    }

    TEST_F(UIWindowLayerTest, AClosingWindowIsDrawnUntilItsTransitionEndsAndTakesNoClick) {
        Show(kShop);
        Show(kReward);
        const ActionLog actions;
        const Vec2 take = CentreOf(El("Take"));

        Close(kReward);
        Run(kStep);
        ASSERT_FALSE(El("reward").rect.IsEmpty());
        DrawAfresh();
        EXPECT_GT(DrawnAt(0, 100), DrawnAt(100)) << "it goes out over the window that was under it";
        CoreManager::GetUIInput().DispatchMouseButtonDown(Button(take.x, take.y, true));
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(take.x, take.y, false));
        EXPECT_TRUE(actions.All().empty());

        Run(kPastTransition);
        EXPECT_TRUE(El("reward").rect.IsEmpty());
        EXPECT_EQ(HitAt(300, 240), &El("Name"));
    }

    TEST_F(UIWindowLayerTest, TheDimGoesWithTheLastWindow) {
        Show(kShop);
        const UIElement& menu = El("Menu");
        const Vec2 at = CentreOf(menu);
        EXPECT_EQ(HitAt(at.x, at.y), Layer().GetDim());

        Close(kShop);
        Run(kStep);
        EXPECT_FALSE(Layer().GetDim()->rect.IsEmpty()) << "it fades out";
        Run(kPastTransition);
        EXPECT_TRUE(Layer().GetDim()->rect.IsEmpty());
        EXPECT_EQ(HitAt(at.x, at.y), &menu);
    }

    TEST_F(UIWindowLayerTest, TheSameIdFromTheQueueShowsAgain) {
        Windows().Enqueue(kReward);
        Windows().Enqueue(kReward);
        Draw();
        Run(kPastTransition);
        const UITransitionComponent& transition = ComponentOf<UITransitionComponent>("reward");
        ASSERT_FALSE(transition.run.IsTransitioning(CoreManager::GetTime().GetTotalTime()));

        Close(kReward);

        ASSERT_TRUE(Windows().Find(kReward));
        const double now = CoreManager::GetTime().GetTotalTime();
        EXPECT_TRUE(transition.run.IsShowing(now));
        EXPECT_EQ(transition.run.Progress(now), 0.0f);
    }

    TEST_F(UIWindowLayerTest, AuthoredHiddenWinsOverOpen) {
        Show("secret"_intern);
        EXPECT_TRUE(El("secret").rect.IsEmpty());
        EXPECT_TRUE(Layer().GetDim()->rect.IsEmpty()) << "nothing is shown to dim under";
        EXPECT_EQ(HitAt(400, 300), nullptr);
    }

    TEST_F(UIWindowLayerTest, TheDimCoversTheCanvasPastTheSafeAreaAndTheValidatorSaysNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(kFittingXml));
        Draw();  // hands the canvas settings to its layout
        for (const PoolString window : {kShop, kReward}) {
            Windows().Clear();
            Windows().Open(window);
            UICanvasLayout& layout = _canvas->GetLayout();
            layout.Invalidate();
            UILayoutContext context;
            context.outputWidth = kSceneOutputWidth;
            context.outputHeight = kSceneOutputHeight;
            context.safeArea = {40.0f, 30.0f, 700.0f, 540.0f};
            layout.Update(context);

            ASSERT_TRUE(Layer().GetDim());
            const UICanvasResolved& resolved = layout.GetResolved();
            EXPECT_LT(resolved.contentBounds.w, resolved.bounds.w) << "the safe area is in effect";
            ExpectRect(Layer().GetDim()->rect, resolved.bounds);
            ExpectRect(Layer().rect, resolved.contentBounds);

            const auto failures = ValidateOnMatrix(layout);
            EXPECT_TRUE(failures.empty()) << window.ToStringView().data() << ": " << DescribeMatrixFailures(failures).c_str();
        }
    }

    TEST_F(UIWindowLayerTest, TheEditorPicksTheLayerAndNotItsDim) {
        Show(kShop);
        const Vec2 at = CentreOf(El("Menu"));
        EXPECT_EQ(_canvas->GetLayout().PickElement(at.x, at.y), &El("Menu"));
    }

    TEST_F(UIWindowLayerTest, ThePreviewIsShownOnlyWhileTheScenesAreEditedAndNoWindowIsOpen) {
        Layer().preview = kReward;
        _canvas->Invalidate();
        Draw();
        EXPECT_TRUE(El("reward").rect.IsEmpty()) << "the game is played";

        CoreManager::GetPlaySession().BeginEditing();
        Draw();
        ASSERT_FALSE(El("reward").rect.IsEmpty());
        EXPECT_FALSE(ComponentOf<UITransitionComponent>("reward").run.IsTransitioning(CoreManager::GetTime().GetTotalTime())) << "no game time passes there";

        Windows().Open(kShop);
        Draw();
        EXPECT_TRUE(El("reward").rect.IsEmpty());
        EXPECT_FALSE(El("shop").rect.IsEmpty());
    }

    TEST_F(UIWindowLayerTest, BackClosesTheWindowDrawnOnTopAlsoTwiceInOneFrame) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(kTwoCanvasesXml));
        Draw();
        Windows().Open(kAlert);
        Windows().Open(kShop);
        Windows().Open(kReward);
        Draw();

        // `reward` is on top of the stack, `alert` on top of the screen
        EXPECT_TRUE(CoreManager::GetUIInput().DispatchBack());
        EXPECT_FALSE(Windows().Find(kAlert));
        EXPECT_EQ(Windows().GetTop(), kReward);

        EXPECT_TRUE(CoreManager::GetUIInput().DispatchBack());
        EXPECT_TRUE(CoreManager::GetUIInput().DispatchBack());
        EXPECT_TRUE(Windows().GetStack().empty());
        EXPECT_FALSE(CoreManager::GetUIInput().DispatchBack());
    }

    TEST_F(UIWindowLayerTest, AWindowNoCanvasShowsTakesNoBack) {
        Windows().Open("nowhere"_intern);
        Windows().Open("secret"_intern);  // authored hidden
        Draw();
        EXPECT_FALSE(CoreManager::GetUIInput().DispatchBack());

        Show(kShop);
        _canvas->_inputEnabled = false;
        EXPECT_FALSE(CoreManager::GetUIInput().DispatchBack());

        _canvas->_inputEnabled = true;
        EXPECT_TRUE(CoreManager::GetUIInput().DispatchBack());
        EXPECT_FALSE(Windows().Find(kShop));
        EXPECT_TRUE(Windows().Find("secret"_intern));
    }

    TEST_F(UIWindowLayerTest, AModalCanvasWithNoWindowKeepsBackFromTheWindowsBelow) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(kTwoCanvasesXml));
        ASSERT_NO_FATAL_FAILURE(UseCanvas("Upper"_intern));
        _canvas->_modal = true;
        Windows().Open(kShop);
        Draw();

        EXPECT_FALSE(CoreManager::GetUIInput().DispatchBack());
        EXPECT_TRUE(Windows().Find(kShop));

        // Its own window still closes, and a hidden modal blocks nothing
        Windows().Open(kAlert);
        Draw();
        EXPECT_TRUE(CoreManager::GetUIInput().DispatchBack());
        EXPECT_FALSE(Windows().Find(kAlert));

        _canvas->_visible = false;
        Draw();
        EXPECT_TRUE(CoreManager::GetUIInput().DispatchBack());
        EXPECT_FALSE(Windows().Find(kShop));
    }

}  // namespace BECore::Tests
