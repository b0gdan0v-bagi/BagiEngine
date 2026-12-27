#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/PointerId.h>
#include <BECore/Input/UIInput.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/Printers.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <Events/SDLEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kMouse = 1;
        constexpr uint32_t kFirstFinger = kFingerPointerBase;
        constexpr uint32_t kSecondFinger = kFingerPointerBase + 1;
        constexpr uint32_t kThirdFinger = kFingerPointerBase + 2;

        // Two buttons, a slider under the first, a panel that only blocks input; nothing is at (600, 400)
        constexpr const char* kPointerXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="First" x="0" y="0" width="100" height="100">
            <components><component type="UIInputClicker" action="First"/></components>
          </element>
          <element type="UIElement" name="Second" x="200" y="0" width="100" height="100">
            <components><component type="UIInputClicker" action="Second"/></components>
          </element>
          <element type="UIElement" name="Volume" x="0" y="200" width="200" height="40">
            <components>
              <component type="UIInputClicker" stateLook="false"/>
              <component type="UISliderComponent" bind="volume" action="SetVolume" minValue="0" maxValue="100" step="1"/>
            </components>
          </element>
          <element type="UIPanel" name="Board" x="400" y="0" width="100" height="100"/>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// What the game got, a letter per event of a pointer: `d` down, `m` motion, `u` up
        class GameRecorder : public SubscriptionHolder {
        public:
            GameRecorder() {
                Subscribe<SDLEvents::MouseButtonDownEvent, &GameRecorder::OnDown>(this);
                Subscribe<SDLEvents::MouseMotionEvent, &GameRecorder::OnMotion>(this);
                Subscribe<SDLEvents::MouseButtonUpEvent, &GameRecorder::OnUp>(this);
            }

            [[nodiscard]] String Of(uint32_t which) const {
                String letters;
                for (const auto& [pointer, letter] : _events) {
                    if (pointer == which) {
                        letters += letter;
                    }
                }
                return letters;
            }

        private:
            void OnDown(const SDLEvents::MouseButtonDownEvent& event) {
                _events.push_back({event.button.which, 'd'});
            }
            void OnMotion(const SDLEvents::MouseMotionEvent& event) {
                _events.push_back({event.motion.which, 'm'});
            }
            void OnUp(const SDLEvents::MouseButtonUpEvent& event) {
                _events.push_back({event.button.which, 'u'});
            }

            Vector<Pair<uint32_t, char>> _events;
        };

        bool Down(uint32_t which, float x, float y) {
            SDL_MouseButtonEvent event = Button(x, y, true);
            event.which = which;
            return CoreManager::GetUIInput().DispatchMouseButtonDown(event);
        }

        bool Up(uint32_t which, float x, float y) {
            SDL_MouseButtonEvent event = Button(x, y, false);
            event.which = which;
            return CoreManager::GetUIInput().DispatchMouseButtonUp(event);
        }

        bool Move(uint32_t which, float x, float y, SDL_MouseButtonFlags held = SDL_BUTTON_LMASK) {
            SDL_MouseMotionEvent event = Motion(x, y, held);
            event.which = which;
            return CoreManager::GetUIInput().DispatchMouseMotion(event);
        }

        /// A finger as the window delivers it: the arrival, then the press
        bool Touch(uint32_t which, float x, float y) {
            Move(which, x, y, 0);
            return Down(which, x, y);
        }

        bool Lift(uint32_t which, float x, float y) {
            const bool consumed = Up(which, x, y);
            CoreManager::GetUIInput().EndHover(which);
            return consumed;
        }

    }  // namespace

    class UICanvasPointerTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            LoadScene(kPointerXml);
            Draw();
        }

        /// @p finger clicks the second button, and the press on the first one that another pointer lost is no click, not even at a late release of @p lost
        void ExpectNobodyIsBlocked(uint32_t lost) {
            const ActionLog log;
            EXPECT_TRUE(Touch(kThirdFinger, 250.0f, 50.0f));
            Lift(kThirdFinger, 250.0f, 50.0f);
            EXPECT_EQ(log.Count("Second"), 1u);

            Up(lost, 50.0f, 50.0f);
            EXPECT_EQ(log.Count("First"), 0u);
            EXPECT_FALSE(El("First").pressed);
        }
    };

    TEST_F(UICanvasPointerTest, ASecondFingerThatDragsTheGameLeavesTheFirstItsClick) {
        const ActionLog log;
        const GameRecorder game;
        ASSERT_TRUE(Touch(kFirstFinger, 50.0f, 50.0f));

        EXPECT_FALSE(Touch(kSecondFinger, 600.0f, 400.0f));
        EXPECT_FALSE(Move(kSecondFinger, 610.0f, 400.0f));
        EXPECT_FALSE(Lift(kSecondFinger, 610.0f, 400.0f));

        EXPECT_EQ(game.Of(kSecondFinger), "mdmu");
        EXPECT_TRUE(El("First").pressed);
        Lift(kFirstFinger, 50.0f, 50.0f);
        EXPECT_EQ(log.Count("First"), 1u);
        EXPECT_EQ(game.Of(kFirstFinger), "");
    }

    TEST_F(UICanvasPointerTest, ADragOfTheGameDoesNotMoveTheSliderAnotherFingerHolds) {
        const ActionLog log;
        const GameRecorder game;
        ASSERT_TRUE(Touch(kFirstFinger, 50.0f, 220.0f));
        const String pressed = log.Values("SetVolume");

        Touch(kSecondFinger, 600.0f, 400.0f);
        Move(kSecondFinger, 650.0f, 400.0f);
        Lift(kSecondFinger, 650.0f, 400.0f);
        EXPECT_EQ(log.Values("SetVolume"), pressed);
        EXPECT_EQ(game.Of(kSecondFinger), "mdmu");

        const size_t values = log.Count("SetVolume");
        EXPECT_TRUE(Move(kFirstFinger, 150.0f, 220.0f));
        EXPECT_EQ(log.Count("SetVolume"), values + 1);
        Lift(kFirstFinger, 150.0f, 220.0f);
    }

    TEST_F(UICanvasPointerTest, ASecondFingerOnAnotherButtonIsConsumedAndDoesNothing) {
        const ActionLog log;
        const GameRecorder game;
        ASSERT_TRUE(Touch(kFirstFinger, 50.0f, 50.0f));

        EXPECT_TRUE(Touch(kSecondFinger, 250.0f, 50.0f));
        EXPECT_FALSE(El("Second").pressed);
        EXPECT_TRUE(Lift(kSecondFinger, 250.0f, 50.0f));

        EXPECT_TRUE(Touch(kSecondFinger, 250.0f, 50.0f));
        EXPECT_TRUE(Move(kSecondFinger, 600.0f, 400.0f));
        EXPECT_TRUE(Lift(kSecondFinger, 600.0f, 400.0f));

        EXPECT_EQ(log.Count("Second"), 0u);
        EXPECT_EQ(game.Of(kSecondFinger), "");
        EXPECT_TRUE(El("First").pressed);
        Lift(kFirstFinger, 50.0f, 50.0f);
        EXPECT_EQ(log.Count("First"), 1u);
    }

    TEST_F(UICanvasPointerTest, AButtonTakenFromOneFingerLeavesTheGameAndTheOtherButtonsToAnother) {
        const ActionLog log;
        const GameRecorder game;
        ASSERT_TRUE(Touch(kFirstFinger, 450.0f, 50.0f));

        EXPECT_FALSE(Touch(kSecondFinger, 600.0f, 400.0f));
        EXPECT_FALSE(Move(kSecondFinger, 610.0f, 400.0f));
        EXPECT_FALSE(Lift(kSecondFinger, 610.0f, 400.0f));
        EXPECT_EQ(game.Of(kSecondFinger), "mdmu");

        EXPECT_TRUE(Touch(kSecondFinger, 250.0f, 50.0f));
        Lift(kSecondFinger, 250.0f, 50.0f);
        EXPECT_EQ(log.Count("Second"), 1u);

        EXPECT_TRUE(Move(kFirstFinger, 600.0f, 400.0f));
        EXPECT_TRUE(Lift(kFirstFinger, 600.0f, 400.0f));
        EXPECT_EQ(game.Of(kFirstFinger), "");
    }

    TEST_F(UICanvasPointerTest, AFingerWhoseHoverEndsWithNoReleaseBlocksNobody) {
        ASSERT_TRUE(Touch(kFirstFinger, 50.0f, 50.0f));
        // What the window sends for a finger lifted during a pause
        CoreManager::GetUIInput().EndHover(kFirstFinger);
        EXPECT_FALSE(El("First").pressed);
        ExpectNobodyIsBlocked(kFirstFinger);
    }

    TEST_F(UICanvasPointerTest, AMouseThatMovesWithNoButtonBlocksNobody) {
        ASSERT_TRUE(Down(kMouse, 50.0f, 50.0f));
        Move(kMouse, 60.0f, 50.0f, 0);
        EXPECT_FALSE(El("First").pressed);
        ExpectNobodyIsBlocked(kMouse);
    }

    TEST_F(UICanvasPointerTest, AReleaseOfAllInputLetsThePressGo) {
        ASSERT_TRUE(Touch(kFirstFinger, 50.0f, 50.0f));
        CoreManager::GetInputMap().ReleaseAll();
        ExpectNobodyIsBlocked(kFirstFinger);
    }

    TEST_F(UICanvasPointerTest, APressOlderThanAReleaseOfAllInputIsNoClick) {
        const ActionLog log;
        ASSERT_TRUE(Down(kMouse, 50.0f, 50.0f));
        CoreManager::GetInputMap().ReleaseAll();
        Up(kMouse, 50.0f, 50.0f);
        EXPECT_EQ(log.Count("First"), 0u);
    }

}  // namespace BECore::Tests
