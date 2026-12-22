#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/PointerId.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UISliderComponent.h>
#include <Common/RecordingRenderer.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr double kFrame = 1.0 / 64.0;  // a binary fraction, so the game clock adds it up exactly
        constexpr int kFrameLimit = 1000;
        constexpr uint32_t kOtherPointer = 7;

        // A screen of 800 x 600 units at scale 1.
        // "Page" (0, 0, 400 x 500) is a vertical stack of 1410: the button "Row" (y 0..60); "Side", a horizontal view (y 60..160) of 800 with the cards "Card", "Volume" (a slider) and "Name" (a
        // field), each 100 wide; "Fit" (y 160..260), a vertical view whose content fits; "Inner" (y 260..360), a vertical view of 150; the dropdown "Pick" (y 360..410); "Tail".
        // "List" (420, 0, 200 x 200) snaps to its rows of 50, of which there are 10. "Strip" (0, 520, 400 x 60) is a horizontal view of 800 with no page around it
        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIScrollView" name="Page" x="0" y="0" width="400" height="500" layout="Stack" direction="Vertical">
            <children>
              <element type="UIElement" name="Row" width="400" height="60" color="40,40,40,255">
                <components><component type="UIInputClicker" action="Row"/></components>
              </element>
              <element type="UIScrollView" name="Side" width="400" height="100" scrollAxis="Horizontal" layout="Stack" direction="Horizontal">
                <children>
                  <element type="UIElement" name="Card" width="100" height="100" color="50,50,50,255">
                    <components><component type="UIInputClicker" action="Card"/></components>
                  </element>
                  <element type="UIElement" name="Volume" width="100" height="60">
                    <components><component type="UISliderComponent" bind="scrollVolume" action="SetVolume"/></components>
                  </element>
                  <element type="UIElement" name="Name" width="100" height="60" color="30,30,30,255">
                    <components><component type="UITextFieldComponent" bind="scrollName"/></components>
                  </element>
                  <element type="UIElement" name="More" width="500" height="100" color="60,60,60,255"/>
                </children>
              </element>
              <element type="UIScrollView" name="Fit" width="400" height="100">
                <children><element type="UIElement" name="Small" x="0" y="0" width="400" height="50" color="70,70,70,255"/></children>
              </element>
              <element type="UIScrollView" name="Inner" width="400" height="100">
                <children><element type="UIElement" name="Deep" x="0" y="0" width="400" height="150" color="80,80,80,255"/></children>
              </element>
              <element type="UIDropdown" name="Pick" width="200" height="50" optionHeight="40" color="90,90,90,255">
                <children>
                  <element type="UIElement" name="First" color="70,70,100,255"><components><component type="UIInputClicker" value="first"/></components></element>
                </children>
              </element>
              <element type="UIElement" name="Tail" width="400" height="1000" color="20,20,20,255"/>
            </children>
          </element>
          <element type="UIScrollView" name="List" x="420" y="0" width="200" height="200" layout="Stack" direction="Vertical" snap="Start">
            <children>
              <element type="UIElement" name="Item" width="200" height="50" color="40,40,40,255"><components><component type="UIInputClicker" action="Item"/></components></element>
              <element type="UIElement" width="200" height="450" color="50,50,50,255"/>
            </children>
          </element>
          <element type="UIScrollView" name="Strip" x="0" y="520" width="400" height="60" scrollAxis="Horizontal">
            <children><element type="UIElement" x="0" y="0" width="800" height="60" color="30,30,30,255"/></children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr Vec2 kRow{200.0f, 30.0f};
        constexpr Vec2 kCard{50.0f, 110.0f};
        constexpr Vec2 kVolume{150.0f, 90.0f};
        constexpr Vec2 kName{250.0f, 90.0f};
        constexpr Vec2 kFit{200.0f, 210.0f};
        constexpr Vec2 kInner{200.0f, 310.0f};
        constexpr Vec2 kPick{100.0f, 385.0f};
        constexpr Vec2 kTail{300.0f, 450.0f};
        constexpr Vec2 kList{520.0f, 100.0f};
        constexpr Vec2 kStrip{200.0f, 550.0f};

        constexpr float kPageMax = 910.0f;

        class UIScrollInputTest : public UISceneFixture {
        protected:
            void SetUp() override {
                UISceneFixture::SetUp();
                CoreManager::GetTime().Reset();
                ASSERT_NO_FATAL_FAILURE(LoadScene(kSceneXml));
                ASSERT_TRUE(_canvas);
                Step();
            }

            void TearDown() override {
                UISceneFixture::TearDown();
                CoreManager::GetTime().Reset();
            }

            /// One frame: game time moves and the canvas is drawn
            void Step(int frames = 1) {
                for (int i = 0; i < frames; ++i) {
                    CoreManager::GetTime().Advance(kFrame);
                    Draw();
                }
            }

            UIScrollView& View(const char* name) const {
                return Get<UIScrollView>(name);
            }

            /// Frames until no view moves; how many ran
            int Settle() {
                const auto moving = [this] {
                    for (const char* name : {"Page", "Side", "Inner", "List", "Strip"}) {
                        if (View(name).GetMotion().IsMoving()) {
                            return true;
                        }
                    }
                    return false;
                };
                int frames = 0;
                while (frames < kFrameLimit && moving()) {
                    Step();
                    ++frames;
                }
                EXPECT_LT(frames, kFrameLimit);
                return frames;
            }

            static bool Down(Vec2 at, uint32_t which = 0) {
                SDL_MouseButtonEvent event = Button(at.x, at.y, true);
                event.which = which;
                return CoreManager::GetUIInput().DispatchMouseButtonDown(event);
            }

            static bool Up(Vec2 at, uint32_t which = 0) {
                SDL_MouseButtonEvent event = Button(at.x, at.y, false);
                event.which = which;
                return CoreManager::GetUIInput().DispatchMouseButtonUp(event);
            }

            static void Move(Vec2 to, uint32_t which = 0) {
                SDL_MouseMotionEvent event = Motion(to.x, to.y, SDL_BUTTON_LMASK);
                event.which = which;
                CoreManager::GetUIInput().DispatchMouseMotion(event);
            }

            /// A press at @p from dragged to @p to over @p frames frames, still held
            void DragHeld(Vec2 from, Vec2 to, int frames = 4) {
                Down(from);
                for (int i = 1; i <= frames; ++i) {
                    const float part = static_cast<float>(i) / static_cast<float>(frames);
                    Move({from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part});
                    Step();
                }
            }

            /// The same, held still long enough to fling nothing, then released
            void DragAndRest(Vec2 from, Vec2 to) {
                DragHeld(from, to);
                Step(10);
                Up(to);
            }

            void Turn(Vec2 at, float dx, float dy) {
                CoreManager::GetUIInput().DispatchMouseWheel(WheelTurn(at.x, at.y, dx, dy));
                Step();
                Settle();
            }

            void Click(Vec2 at) {
                Down(at);
                Up(at);
                Step();
            }

            ActionLog _actions;
        };

    }  // namespace

    TEST_F(UIScrollInputTest, APressThatDoesNotMoveClicksWhatIsInTheView) {
        Down(kRow);
        Move({kRow.x, kRow.y - UIScrollGesture::kSlop});
        Up({kRow.x, kRow.y - UIScrollGesture::kSlop});

        EXPECT_EQ(_actions.Count("Row"), 1u);
        EXPECT_EQ(View("Page").GetOffset(), 0.0f);
    }

    TEST_F(UIScrollInputTest, ADragPastTheSlopScrollsAndClicksNothing) {
        Down(kRow);
        Move({kRow.x, kRow.y - 20.0f});
        EXPECT_FLOAT_EQ(View("Page").GetOffset(), 20.0f - UIScrollGesture::kSlop) << "the content follows from where the drag began, not with a jump";
        EXPECT_FALSE(El("Row").pressed);
        EXPECT_FALSE(El("Row").hovered);

        Move(kRow);
        Move({kRow.x, kRow.y - 25.0f});
        Up({kRow.x, kRow.y - 25.0f});

        EXPECT_FLOAT_EQ(View("Page").GetOffset(), 25.0f - UIScrollGesture::kSlop);
        EXPECT_EQ(_actions.Total(), 0u);
    }

    TEST_F(UIScrollInputTest, ADragGoesToTheViewOfItsDirection) {
        DragAndRest(kCard, {kCard.x - 40.0f, kCard.y + 5.0f});
        EXPECT_GT(View("Side").GetOffset(), 0.0f);
        EXPECT_EQ(View("Page").GetOffset(), 0.0f);

        const float side = View("Side").GetOffset();
        DragAndRest(kCard, {kCard.x + 5.0f, kCard.y - 40.0f});
        EXPECT_EQ(View("Side").GetOffset(), side);
        EXPECT_GT(View("Page").GetOffset(), 0.0f);
        EXPECT_EQ(_actions.Total(), 0u);

        // No view of the chain goes sideways: the press stays the element's
        View("Page").ScrollTo(0.0f);
        Down(kRow);
        Move({kRow.x + 50.0f, kRow.y});
        Up({kRow.x + 50.0f, kRow.y});
        EXPECT_EQ(View("Page").GetOffset(), 0.0f);
        EXPECT_EQ(_actions.Count("Row"), 1u);
    }

    TEST_F(UIScrollInputTest, AViewWhoseContentFitsLeavesTheDragAndTheWheelToTheOuterOne) {
        DragAndRest(kFit, {kFit.x, kFit.y - 50.0f});
        EXPECT_GT(View("Page").GetOffset(), 0.0f);
        EXPECT_EQ(View("Fit").GetOffset(), 0.0f);

        View("Page").ScrollTo(0.0f);
        Turn(kFit, 0.0f, -1.0f);
        EXPECT_FLOAT_EQ(View("Page").GetOffset(), UIScrollModel::kWheelStep);
    }

    TEST_F(UIScrollInputTest, ASliderKeepsItsSidewaysDragAndGivesAwayTheOther) {
        Down(kVolume);
        const size_t atPress = _actions.Count("SetVolume");
        Move({kVolume.x + 30.0f, kVolume.y});
        Move({kVolume.x + 40.0f, kVolume.y - 40.0f});
        Up({kVolume.x + 40.0f, kVolume.y - 40.0f});
        EXPECT_GT(_actions.Count("SetVolume"), atPress);
        EXPECT_EQ(View("Side").GetOffset(), 0.0f);
        EXPECT_EQ(View("Page").GetOffset(), 0.0f) << "the gesture was the slider's from its first direction on";

        DragAndRest(kVolume, {kVolume.x, kVolume.y - 60.0f});
        EXPECT_GT(View("Page").GetOffset(), 0.0f);
    }

    TEST_F(UIScrollInputTest, OnlyAFieldThatIsTypedIntoKeepsItsSidewaysDrag) {
        DragAndRest(kName, {kName.x - 40.0f, kName.y});
        const float scrolled = View("Side").GetOffset();
        EXPECT_GT(scrolled, 0.0f);

        View("Side").ScrollTo(0.0f);
        Click(kName);
        ASSERT_EQ(_canvas->GetTextFocus(), &El("Name"));
        DragAndRest(kName, {kName.x - 40.0f, kName.y});
        EXPECT_EQ(View("Side").GetOffset(), 0.0f);
    }

    TEST_F(UIScrollInputTest, AReleaseFlingsOverTheNextFrames) {
        DragHeld(kTail, {kTail.x, kTail.y - 200.0f});
        const float held = View("Page").GetOffset();
        Up({kTail.x, kTail.y - 200.0f});
        Step();
        const float first = View("Page").GetOffset();
        Step();

        EXPECT_GT(first, held);
        EXPECT_GT(View("Page").GetOffset(), first);
        EXPECT_GT(Settle(), 10);
        const float rest = View("Page").GetOffset();
        Step(5);
        EXPECT_EQ(View("Page").GetOffset(), rest);
        EXPECT_EQ(_actions.Total(), 0u);
    }

    TEST_F(UIScrollInputTest, ADragPastTheStartBouncesBack) {
        DragHeld(kRow, {kRow.x, kRow.y + 100.0f});
        EXPECT_LT(View("Page").GetOffset(), 0.0f);
        EXPECT_GT(El("Row").rect.y, 0.0f) << "the content is shown pulled away";

        Up({kRow.x, kRow.y + 100.0f});
        Settle();

        EXPECT_EQ(View("Page").GetOffset(), 0.0f);
        EXPECT_FLOAT_EQ(El("Row").rect.y, 0.0f);
    }

    TEST_F(UIScrollInputTest, ASnappingListComesToRestOnAnItem) {
        DragAndRest(kList, {kList.x, kList.y - 40.0f});
        Step();
        Settle();
        EXPECT_FLOAT_EQ(View("List").GetOffset(), 50.0f);

        Turn(kList, 0.0f, -1.0f);
        EXPECT_FLOAT_EQ(View("List").GetOffset(), 300.0f) << "the next point after the first item is the end: the second item is 450 high";
        Turn(kList, 0.0f, 1.0f);
        EXPECT_FLOAT_EQ(View("List").GetOffset(), 50.0f);
    }

    TEST_F(UIScrollInputTest, APressThatStopsAViewInFlightPressesNothing) {
        DragHeld(kRow, {kRow.x, kRow.y + 100.0f});  // past the start, so the release springs back
        Up({kRow.x, kRow.y + 100.0f});
        Step();
        ASSERT_TRUE(View("Page").GetMotion().IsCoasting());
        const float stopped = View("Page").GetOffset();
        const Vec2 onRow{kRow.x, El("Row").rect.y + 30.0f};

        ASSERT_TRUE(Down(onRow));
        EXPECT_FALSE(El("Row").pressed);
        Step(3);
        EXPECT_EQ(View("Page").GetOffset(), stopped) << "held where the finger caught it";
        Up(onRow);
        Settle();

        EXPECT_EQ(_actions.Count("Row"), 0u);
        EXPECT_EQ(View("Page").GetOffset(), 0.0f) << "it goes on back once let go";
    }

    TEST_F(UIScrollInputTest, APressDuringAWheelGlideStopsItAndPresses) {
        CoreManager::GetUIInput().DispatchMouseWheel(WheelTurn(kTail.x, kTail.y, 0.0f, -0.25f));
        Step();
        ASSERT_TRUE(View("Page").GetMotion().IsMoving());
        const float stopped = View("Page").GetOffset();
        const Vec2 onRow{kRow.x, El("Row").rect.y + 30.0f};

        Down(onRow);
        Step(3);
        EXPECT_EQ(View("Page").GetOffset(), stopped);
        Up(onRow);

        EXPECT_EQ(_actions.Count("Row"), 1u);
    }

    TEST_F(UIScrollInputTest, ASecondFingerDoesNothingWhileAViewIsHeld) {
        const uint32_t first = kFingerPointerBase;
        const uint32_t second = kFingerPointerBase + kOtherPointer;
        Down(kTail, first);
        Move({kTail.x, kTail.y - 30.0f}, first);
        const float offset = View("Page").GetOffset();

        EXPECT_TRUE(Down(kList, second)) << "consumed";
        EXPECT_FALSE(El("Item").pressed);
        Move({kList.x, kList.y - 80.0f}, second);
        EXPECT_EQ(View("List").GetOffset(), 0.0f);
        Up(kList, second);
        EXPECT_EQ(_actions.Total(), 0u);

        Move({kTail.x, kTail.y - 60.0f}, first);
        EXPECT_FLOAT_EQ(View("Page").GetOffset(), offset + 30.0f) << "the first still drags";
        Up({kTail.x, kTail.y - 60.0f}, first);
    }

    TEST_F(UIScrollInputTest, TheWheelScrollsTheInnermostViewThatCanMove) {
        Turn(kInner, 0.0f, -1.0f);
        EXPECT_FLOAT_EQ(View("Inner").GetOffset(), 50.0f) << "its end";
        EXPECT_EQ(View("Page").GetOffset(), 0.0f);

        Turn(kInner, 0.0f, -1.0f);
        EXPECT_FLOAT_EQ(View("Page").GetOffset(), UIScrollModel::kWheelStep) << "the inner one has nowhere to go";
        Turn({kInner.x, kInner.y - UIScrollModel::kWheelStep}, 0.0f, 1.0f);
        EXPECT_EQ(View("Inner").GetOffset(), 0.0f);
        EXPECT_FLOAT_EQ(View("Page").GetOffset(), UIScrollModel::kWheelStep);
    }

    TEST_F(UIScrollInputTest, AHorizontalViewTakesTheUpAndDownWheelOnlyWithoutAPage) {
        Turn(kCard, 0.0f, -1.0f);
        EXPECT_EQ(View("Side").GetOffset(), 0.0f);
        EXPECT_GT(View("Page").GetOffset(), 0.0f);

        Turn({kCard.x, kCard.y - View("Page").GetOffset()}, 1.0f, 0.0f);
        EXPECT_FLOAT_EQ(View("Side").GetOffset(), UIScrollModel::kWheelStep);

        Turn(kStrip, 0.0f, -1.0f);
        EXPECT_FLOAT_EQ(View("Strip").GetOffset(), UIScrollModel::kWheelStep);
    }

    TEST_F(UIScrollInputTest, TheWheelOverAnOpenPopupLeavesThePageAndAMovingPageClosesIt) {
        auto& pick = Get<UIDropdown>("Pick");
        Click(kPick);
        ASSERT_TRUE(pick.IsPopupOpen());
        const Rect option = El("First").rect;
        ASSERT_FALSE(option.IsEmpty());

        Turn({option.x + 10.0f, option.y + 10.0f}, 0.0f, -1.0f);
        EXPECT_EQ(View("Page").GetOffset(), 0.0f);
        EXPECT_TRUE(pick.IsPopupOpen());

        Turn(kRow, 0.0f, -1.0f);
        EXPECT_GT(View("Page").GetOffset(), 0.0f);
        EXPECT_FALSE(pick.IsPopupOpen());
    }

    TEST_F(UIScrollInputTest, ADisabledOrHiddenViewScrollsNothingAndStops) {
        View("Page").groupDisabled = true;
        DragAndRest(kTail, {kTail.x, kTail.y - 100.0f});
        Turn(kTail, 0.0f, -1.0f);
        EXPECT_EQ(View("Page").GetOffset(), 0.0f);

        View("Page").groupDisabled = false;
        DragHeld(kTail, {kTail.x, kTail.y - 100.0f});
        Up({kTail.x, kTail.y - 100.0f});
        ASSERT_TRUE(View("Page").GetMotion().IsCoasting());
        _canvas->_visible = false;
        Step();
        EXPECT_FALSE(View("Page").GetMotion().IsMoving());
        const float offset = View("Page").GetOffset();
        _canvas->_visible = true;
        Step(5);
        EXPECT_EQ(View("Page").GetOffset(), offset);
    }

    TEST_F(UIScrollInputTest, ADisabledViewIsCutToContentThatShrank) {
        UIScrollView& page = View("Page");
        page.ScrollTo(kPageMax);
        page.groupDisabled = true;
        ASSERT_TRUE(_canvas->SetElementVisible("Row"_intern, false));
        Step();
        EXPECT_GT(page.GetOffset(), 0.0f);
        EXPECT_LT(page.GetMaxOffset(), kPageMax);
        EXPECT_LE(page.GetOffset(), page.GetMaxOffset());

        // Nor is one left past an end that is disabled while dragged there
        page.groupDisabled = false;
        DragHeld(kTail, {kTail.x, kTail.y - 100.0f});
        ASSERT_GT(page.GetOffset(), page.GetMaxOffset());
        page.groupDisabled = true;
        Step();
        EXPECT_FLOAT_EQ(page.GetOffset(), page.GetMaxOffset());
        Up({kTail.x, kTail.y - 100.0f});
    }

    TEST_F(UIScrollInputTest, AnAnimatedScrollGlidesToItsTarget) {
        View("Page").ScrollTo(kPageMax, true);
        EXPECT_EQ(View("Page").GetOffset(), 0.0f);
        Step();
        EXPECT_GT(View("Page").GetOffset(), 0.0f);
        EXPECT_LT(View("Page").GetOffset(), kPageMax);
        Settle();
        EXPECT_FLOAT_EQ(View("Page").GetOffset(), kPageMax);

        View("List").ScrollToItem(1, true);
        Step();
        Settle();
        EXPECT_FLOAT_EQ(View("List").GetOffset(), 50.0f);
    }

    TEST_F(UIScrollInputTest, ABarShowsWhileItsViewMovesAndFadesAfter) {
        UIScrollView& page = View("Page");
        EXPECT_EQ(page.GetThumbOpacity(), 0.0f);
        Turn(kTail, 0.0f, -1.0f);
        ASSERT_FALSE(page.GetMotion().IsMoving());
        EXPECT_EQ(page.GetThumbOpacity(), 1.0f);

        const auto frames = [](double seconds) { return static_cast<int>(seconds / kFrame); };
        Step(frames(UIScrollView::kThumbLingerSeconds * 0.5));
        EXPECT_EQ(page.GetThumbOpacity(), 1.0f);
        Step(frames(UIScrollView::kThumbLingerSeconds * 0.5 + UIScrollView::kThumbFadeSeconds * 0.5));
        EXPECT_GT(page.GetThumbOpacity(), 0.0f);
        EXPECT_LT(page.GetThumbOpacity(), 1.0f);
        Step(frames(UIScrollView::kThumbFadeSeconds));
        EXPECT_EQ(page.GetThumbOpacity(), 0.0f);
    }

    TEST_F(UIScrollInputTest, TheThumbIsDrawnOverTheContentAndNotClippedByItsView) {
        const auto drawn = [this]() -> const DrawCall* {
            for (const DrawCall& call : _renderer->calls) {
                if (call.kind == DrawKind::Geometry && call.color.r == UIScrollView::kThumbFallback.r && call.color.g == UIScrollView::kThumbFallback.g) {
                    return &call;
                }
            }
            return nullptr;
        };
        _renderer->calls.clear();
        Step();
        EXPECT_EQ(drawn(), nullptr);

        View("Page").scrollBar = UIScrollBarMode::Always;
        _renderer->calls.clear();
        Step();
        const DrawCall* thumb = drawn();
        ASSERT_NE(thumb, nullptr);
        EXPECT_FALSE(thumb->clip.has_value());
        const Rect expected = View("Page").GetThumbRect();
        EXPECT_NEAR(thumb->rect.x + thumb->rect.w * 0.5f, expected.x + expected.w * 0.5f, 1.0f);
        EXPECT_NEAR(thumb->rect.y + thumb->rect.h * 0.5f, expected.y + expected.h * 0.5f, 1.0f);
        // After the last element of the view, before what follows it in the tree
        const auto index = static_cast<size_t>(thumb - _renderer->calls.data());
        ASSERT_GT(index, 0u);
        EXPECT_TRUE(_renderer->calls[index - 1].clip.has_value());
    }

    TEST_F(UIScrollInputTest, DraggingTheThumbMovesTheContentAndPressesNothingBelow) {
        UIScrollView& page = View("Page");
        page.scrollBar = UIScrollBarMode::Always;
        Step();
        const Vec2 grip{page.rect.x + page.rect.w - 10.0f, kRow.y};
        const float travel = page.rect.h - 2.0f * UIScrollView::kThumbMargin - page.GetThumbRect().h;
        const float perUnit = page.GetMaxOffset() / travel;

        Down(grip);
        EXPECT_FALSE(El("Row").pressed);
        Move({grip.x, grip.y + 3.0f});
        EXPECT_NEAR(page.GetOffset(), 3.0f * perUnit, 0.01f) << "no slop";
        Move({grip.x - 100.0f, grip.y + 100.0f});
        EXPECT_NEAR(page.GetOffset(), 100.0f * perUnit, 0.01f) << "the other axis does not count";
        Move({grip.x, grip.y + 2000.0f});
        EXPECT_FLOAT_EQ(page.GetOffset(), page.GetMaxOffset()) << "no rubber band";
        Move({grip.x, grip.y + 50.0f});
        EXPECT_NEAR(page.GetOffset(), 50.0f * perUnit, 0.01f) << "from where it was taken";
        Move(grip);
        EXPECT_EQ(page.GetOffset(), 0.0f);
        Up(grip);
        Step();

        EXPECT_FALSE(page.GetMotion().IsMoving());
        Click(grip);
        EXPECT_EQ(_actions.Total(), 0u) << "a tap on the bar is no click either";

        page.scrollBar = UIScrollBarMode::Auto;
        Step(static_cast<int>((UIScrollView::kThumbLingerSeconds + UIScrollView::kThumbFadeSeconds) / kFrame) + 2);
        Click(grip);
        EXPECT_EQ(_actions.Count("Row"), 1u) << "a bar that is gone gives the press back";
    }

    TEST_F(UIScrollInputTest, AHeldThumbKeepsTheBarShown) {
        UIScrollView& page = View("Page");
        Turn(kTail, 0.0f, -1.0f);
        const Vec2 grip{page.rect.x + page.rect.w - 10.0f, kTail.y};
        Down(grip);
        ASSERT_TRUE(page.IsThumbHeld());
        const int longAfter = static_cast<int>((UIScrollView::kThumbLingerSeconds + UIScrollView::kThumbFadeSeconds) / kFrame) + 2;
        Step(longAfter);
        EXPECT_EQ(page.GetThumbOpacity(), 1.0f);
        Up(grip);
        Step(longAfter);
        EXPECT_FALSE(page.IsThumbHeld());
        EXPECT_EQ(page.GetThumbOpacity(), 0.0f);
    }

    TEST_F(UIScrollInputTest, AThumbLetGoOfASnappingListGoesOnToAnItem) {
        UIScrollView& list = View("List");
        list.scrollBar = UIScrollBarMode::Always;
        Step();
        const Vec2 grip{list.rect.x + list.rect.w - 10.0f, 30.0f};
        DragHeld(grip, {grip.x, grip.y + 16.0f});
        ASSERT_GT(list.GetOffset(), 30.0f);
        ASSERT_LT(list.GetOffset(), 50.0f);
        Up({grip.x, grip.y + 16.0f});
        Step();
        Settle();
        EXPECT_FLOAT_EQ(list.GetOffset(), 50.0f);
    }

    TEST_F(UIScrollInputTest, DisablingWhatHoldsAViewStopsItsInertia) {
        UIScrollView& side = View("Side");
        DragHeld(kCard, {kCard.x - 40.0f, kCard.y}, 2);
        Up({kCard.x - 40.0f, kCard.y});
        ASSERT_TRUE(side.GetMotion().IsCoasting());

        View("Page").groupDisabled = true;
        Step();
        EXPECT_FALSE(side.GetMotion().IsMoving());
        const float offset = side.GetOffset();
        View("Page").groupDisabled = false;
        Step(5);
        EXPECT_EQ(side.GetOffset(), offset);
    }

    TEST_F(UIScrollInputTest, AMotionWithNoButtonEndsAGestureWhoseReleaseWasLost) {
        const uint32_t finger = kFingerPointerBase;
        DragHeld(kTail, {kTail.x, kTail.y - 50.0f});
        CoreManager::GetUIInput().DispatchMouseMotion(Motion(kTail.x, kTail.y - 50.0f));

        Down(kList, finger);
        Move({kList.x, kList.y - 60.0f}, finger);
        EXPECT_GT(View("List").GetOffset(), 0.0f);
        Up({kList.x, kList.y - 60.0f}, finger);
    }

}  // namespace BECore::Tests
