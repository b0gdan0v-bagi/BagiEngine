#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/PointerId.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIWindows.h>
#include <Common/Printers.h>
#include <Common/Require.h>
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

        // Left and Right get a held control each, Press is an ordinary button, nothing is at (600, 400)
        constexpr const char* kHoldXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Left" x="0" y="0" width="100" height="100"/>
          <element type="UIElement" name="Right" x="200" y="0" width="100" height="100"/>
          <element type="UIElement" name="Press" x="400" y="0" width="100" height="100">
            <components><component type="UIInputClicker" action="Press"/></components>
          </element>
          <element type="UIDropdown" name="Pick" x="600" y="0" width="120" height="40" optionHeight="40">
            <children><element type="UIElement" name="One"><components><component type="UIInputClicker" value="1"/></components></element></children>
          </element>
          <element type="UIWindowLayer" name="Windows" anchor="Stretch" dimColor="0,0,0,160">
            <children><element type="UIPanel" name="shop" anchor="Center" width="100" height="100" visible="true"/></children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Other"/>
</scenes></SceneManager>)";

        /// What a held control is told
        class HoldProbe : public UIComponent {
        public:
            [[nodiscard]] bool MakesInteractive() const override {
                return true;
            }
            [[nodiscard]] bool HoldsPointer() const override {
                return true;
            }
            void OnHold(UIElement&, uint32_t which, float x, float y) override {
                holds.push_back({which, {x, y}});
                if (onHold) {
                    std::exchange(onHold, {})();
                }
            }
            void OnHoldEnd(UIElement&, uint32_t which) override {
                ends.push_back(which);
            }

            Vector<Pair<uint32_t, Pair<float, float>>> holds;
            Vector<uint32_t> ends;
            MoveOnlyFunction<void()> onHold;
        };

        class RawMouseRecorder : public SubscriptionHolder {
        public:
            RawMouseRecorder() {
                Subscribe<SDLEvents::MouseButtonDownEvent, &RawMouseRecorder::OnDown>(this);
                Subscribe<SDLEvents::MouseMotionEvent, &RawMouseRecorder::OnMotion>(this);
            }

            int downs = 0;
            int motions = 0;

        private:
            void OnDown(const SDLEvents::MouseButtonDownEvent&) {
                ++downs;
            }
            void OnMotion(const SDLEvents::MouseMotionEvent&) {
                ++motions;
            }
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

        void Lift(uint32_t which, float x, float y) {
            Up(which, x, y);
            CoreManager::GetUIInput().EndHover(which);
        }

    }  // namespace

    class UICanvasHoldTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            CoreManager::GetUIWindows().Clear();
            LoadScene(kHoldXml);
            _left = Hold("Left");
            _right = Hold("Right");
            Draw();
        }

        void TearDown() override {
            _left.Reset();
            _right.Reset();
            CoreManager::GetUIWindows().Clear();
            UISceneFixture::TearDown();
        }

        IntrusivePtr<HoldProbe> Hold(const char* name) {
            auto probe = New<HoldProbe>();
            El(name).components.push_back(probe);
            _canvas->Invalidate();
            return probe;
        }

        /// A finger holds Left, @p ending happens: the hold ends once, and the finger's later events add nothing
        void ExpectEndsOnce(FunctionRef<void()> ending) {
            const IntrusivePtr<UIElement> element(&El("Left"));
            ASSERT_TRUE(Touch(kFirstFinger, 50.0f, 50.0f));
            ASSERT_TRUE(element->held);

            ending();
            EXPECT_EQ(_left->ends, Vector<uint32_t>{kFirstFinger});
            EXPECT_FALSE(element->held);

            const size_t holds = _left->holds.size();
            Move(kFirstFinger, 60.0f, 50.0f);
            Lift(kFirstFinger, 60.0f, 50.0f);
            EXPECT_EQ(_left->holds.size(), holds);
            EXPECT_EQ(_left->ends.size(), 1u);
        }

        IntrusivePtr<HoldProbe> _left;
        IntrusivePtr<HoldProbe> _right;
    };

    TEST_F(UICanvasHoldTest, TwoFingersHoldTwoControlsWhileAThirdClicksAButton) {
        ActionLog log;

        EXPECT_TRUE(Touch(kFirstFinger, 10.0f, 20.0f));
        EXPECT_TRUE(Touch(kSecondFinger, 250.0f, 50.0f));
        EXPECT_TRUE(Touch(kThirdFinger, 450.0f, 50.0f));
        EXPECT_TRUE(El("Left").GetVisualState().pressed);
        EXPECT_TRUE(El("Press").GetVisualState().pressed);
        Lift(kThirdFinger, 450.0f, 50.0f);
        EXPECT_EQ(log.Count("Press"), 1u);

        // A held control follows its finger wherever it goes
        EXPECT_TRUE(Move(kFirstFinger, 700.0f, 500.0f));
        EXPECT_EQ(Back(_left->holds).second, (Pair<float, float>{700.0f, 500.0f}));
        EXPECT_TRUE(El("Left").GetVisualState().pressed);

        Lift(kFirstFinger, 700.0f, 500.0f);
        EXPECT_EQ(_left->ends, Vector<uint32_t>{kFirstFinger});
        EXPECT_TRUE(El("Right").held);
        EXPECT_TRUE(_right->ends.empty());
        Lift(kSecondFinger, 250.0f, 50.0f);
        EXPECT_EQ(_right->ends, Vector<uint32_t>{kSecondFinger});
        EXPECT_EQ(_right->holds.size(), 1u);
    }

    TEST_F(UICanvasHoldTest, AFingerThatLetsGoOfAControlLeavesTheLookOfAButtonAnotherFingerPresses) {
        Touch(kSecondFinger, 450.0f, 50.0f);
        Touch(kFirstFinger, 50.0f, 50.0f);

        Lift(kFirstFinger, 50.0f, 50.0f);

        EXPECT_TRUE(El("Press").GetVisualState().pressed);
        Lift(kSecondFinger, 450.0f, 50.0f);
    }

    TEST_F(UICanvasHoldTest, AFurtherPointerOnAHeldControlIsConsumedAndIgnored) {
        ActionLog log;
        Touch(kFirstFinger, 50.0f, 50.0f);
        EXPECT_TRUE(Touch(kSecondFinger, 60.0f, 60.0f));
        Touch(kThirdFinger, 450.0f, 50.0f);

        EXPECT_TRUE(Move(kSecondFinger, 600.0f, 400.0f));
        Lift(kSecondFinger, 600.0f, 400.0f);
        EXPECT_EQ(_left->holds.size(), 1u);
        EXPECT_TRUE(_left->ends.empty());

        // Neither its motion nor its release was the button's
        Lift(kThirdFinger, 450.0f, 50.0f);
        EXPECT_EQ(log.Count("Press"), 1u);
        Lift(kFirstFinger, 50.0f, 50.0f);
        EXPECT_EQ(_left->ends.size(), 1u);
    }

    TEST_F(UICanvasHoldTest, ADragOfTheGameBesideAHeldControlStaysTheGames) {
        Touch(kFirstFinger, 50.0f, 50.0f);
        const RawMouseRecorder game;

        EXPECT_FALSE(Down(kMouse, 600.0f, 400.0f));
        EXPECT_FALSE(Move(kMouse, 610.0f, 400.0f));
        Up(kMouse, 610.0f, 400.0f);

        EXPECT_EQ(game.downs, 1);
        EXPECT_EQ(game.motions, 1);
        EXPECT_TRUE(El("Left").held);
        Lift(kFirstFinger, 50.0f, 50.0f);
    }

    TEST_F(UICanvasHoldTest, APointerWhoseReleaseNeverCameEndsItsHoldAtItsNextEvent) {
        Down(kMouse, 50.0f, 50.0f);
        Move(kMouse, 60.0f, 50.0f, 0);
        EXPECT_EQ(_left->ends.size(), 1u);

        Down(kMouse, 50.0f, 50.0f);
        Down(kMouse, 250.0f, 50.0f);
        EXPECT_EQ(_left->ends.size(), 2u);
        EXPECT_TRUE(El("Right").held);
        Up(kMouse, 250.0f, 50.0f);
        EXPECT_EQ(_right->ends.size(), 1u);
    }

    TEST_F(UICanvasHoldTest, AReleaseThatOnlyEndsTheHoverEndsTheHold) {
        // What the window sends for a finger lifted during a pause: no up, then the end of its hover
        ExpectEndsOnce([] { CoreManager::GetUIInput().EndHover(kFirstFinger); });
    }

    TEST_F(UICanvasHoldTest, AHiddenCanvasEndsItsHolds) {
        ExpectEndsOnce([this] {
            _canvas->_visible = false;
            Draw();
        });
    }

    // A hidden node has no draw entry: the scene's update is what ends the hold
    TEST_F(UICanvasHoldTest, ACanvasOnAHiddenNodeEndsItsHoldsWithNoDraw) {
        ExpectEndsOnce([this] {
            _canvas->GetNode().SetVisible(false);
            _manager->GetSceneByName("Main"_intern)->Update();
        });
    }

    TEST_F(UICanvasHoldTest, ACanvasUnderAHiddenParentEndsItsHoldsWithNoDraw) {
        ExpectEndsOnce([this] {
            Scene& scene = Require(_manager->GetSceneByName("Main"_intern));
            scene.GetRootNode().SetVisible(false);
            scene.Update();
        });
    }

    TEST_F(UICanvasHoldTest, ACanvasWithItsInputOffEndsItsHoldsAtTheDraw) {
        ExpectEndsOnce([this] {
            _canvas->_inputEnabled = false;
            Draw();
        });
    }

    TEST_F(UICanvasHoldTest, ADisabledCanvasEndsItsHolds) {
        ExpectEndsOnce([this] { _canvas->SetEnabled(false); });
    }

    TEST_F(UICanvasHoldTest, AnElementThatIsHiddenEndsItsHold) {
        ExpectEndsOnce([this] {
            _canvas->SetElementVisible("Left"_intern, false);
            Draw();
        });
    }

    TEST_F(UICanvasHoldTest, AnElementThatLeavesTheTreeEndsItsHold) {
        ExpectEndsOnce([this] {
            _canvas->GetRoot().children.erase(_canvas->GetRoot().children.begin());
            _canvas->Invalidate();
            Draw();
        });
    }

    TEST_F(UICanvasHoldTest, AnElementThatIsDisabledEndsItsHold) {
        ExpectEndsOnce([this] {
            El("Left").groupDisabled = true;
            Draw();
        });
    }

    TEST_F(UICanvasHoldTest, AnElementThatTakesAnotherItemOfAListEndsItsHold) {
        ExpectEndsOnce([this] {
            El("Left").Recycle();
            Draw();
        });
    }

    TEST_F(UICanvasHoldTest, AnElementAWindowCoversEndsItsHold) {
        ExpectEndsOnce([this] {
            CoreManager::GetUIWindows().Open("shop"_intern);
            Draw();
        });
    }

    TEST_F(UICanvasHoldTest, AReleaseOfAllInputEndsTheHold) {
        ExpectEndsOnce([this] {
            CoreManager::GetInputMap().ReleaseAll();
            Draw();
        });
    }

    TEST_F(UICanvasHoldTest, ASceneThatWasSwitchedAwayHoldsNothingWhenItIsBack) {
        ExpectEndsOnce([this] {
            Draw("Other"_intern);
            Draw();
        });
    }

    TEST_F(UICanvasHoldTest, APointerThatMovesOnAfterASceneSwitchEndsTheHold) {
        ExpectEndsOnce([this] {
            _manager->SetActiveScene("Other"_intern);
            Move(kFirstFinger, 60.0f, 50.0f);
        });
    }

    TEST_F(UICanvasHoldTest, ADestroyedCanvasEndsItsHolds) {
        ExpectEndsOnce([this] {
            _canvas.Reset();
            _manager.Reset();
        });
    }

    TEST_F(UICanvasHoldTest, APressMayDestroyTheCanvasItCameTo) {
        const IntrusivePtr<UIElement> element(&El("Left"));
        _left->onHold = [this] {
            _canvas.Reset();
            _manager.Reset();
        };

        EXPECT_TRUE(Touch(kFirstFinger, 50.0f, 50.0f));
        Lift(kFirstFinger, 50.0f, 50.0f);

        EXPECT_EQ(_left->ends.size(), 1u);
        EXPECT_FALSE(element->held);
    }

    TEST_F(UICanvasHoldTest, AChangedDrawOrderKeepsTheHold) {
        Touch(kFirstFinger, 50.0f, 50.0f);
        // A node drawn before the HUD moves its place in the input order, and UIInput forgets the capture with it
        const int before = _canvas->GetInputOrder();
        _canvas->GetNode().GetParent()->AddChild("Under"_intern);
        Draw();
        ASSERT_NE(_canvas->GetInputOrder(), before);

        EXPECT_TRUE(Move(kFirstFinger, 70.0f, 50.0f));
        EXPECT_EQ(Back(_left->holds).second.first, 70.0f);
        Lift(kFirstFinger, 70.0f, 50.0f);
        EXPECT_EQ(_left->ends.size(), 1u);
    }

    TEST_F(UICanvasHoldTest, APressBesideAnOpenListOnlyClosesIt) {
        Down(kMouse, 650.0f, 20.0f);
        Up(kMouse, 650.0f, 20.0f);
        Draw();
        ASSERT_TRUE(El("Pick").IsPopupOpen());

        EXPECT_TRUE(Down(kMouse, 50.0f, 50.0f));
        Up(kMouse, 50.0f, 50.0f);

        EXPECT_FALSE(El("Pick").IsPopupOpen());
        EXPECT_TRUE(_left->holds.empty());
    }

    TEST_F(UICanvasHoldTest, ALockedOrDisabledControlTakesThePressAndHoldsNothing) {
        El("Left").groupDisabled = true;
        El("Right").inputLocked = true;

        EXPECT_TRUE(Touch(kFirstFinger, 50.0f, 50.0f));
        EXPECT_TRUE(Touch(kSecondFinger, 250.0f, 50.0f));

        EXPECT_TRUE(_left->holds.empty());
        EXPECT_TRUE(_right->holds.empty());
        Lift(kFirstFinger, 50.0f, 50.0f);
        Lift(kSecondFinger, 250.0f, 50.0f);
        EXPECT_TRUE(_left->ends.empty());
    }

}  // namespace BECore::Tests
