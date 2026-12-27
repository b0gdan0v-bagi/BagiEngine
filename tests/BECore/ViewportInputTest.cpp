#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/UIInput.h>
#include <BECore/PointerTargetComponentTest.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIInputClicker.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Common/UITestSupport.h>
#include <Events/InputEvents.h>
#include <Events/SDLEvents.h>
#include <Widgets/SceneEditor/SceneSelection.h>
#include <Widgets/Viewport/ViewportInput.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Screen units equal pixels (800 x 600). One button, Box (100, 100, 200 x 80), and two scene targets, Pad (20, 300, 100 x 100) and Dial (400, 300, 100 x 100); the rest of the image is empty
        // ground.
        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Box" x="100" y="100" width="200" height="80" color="40,40,40,255">
            <components><component type="UIInputClicker" action="Boxed"/></components>
          </element>
        </elements>
      </component>
    </components></node>
    <node name="Pad" layer="5"><components>
      <component type="TransformComponent" x="20" y="300"/>
      <component type="RectComponent" width="100" height="100"/>
      <component type="ClickableComponent" actionName="Padded"/>
    </components></node>
    <node name="Dial" layer="4"><components>
      <component type="TransformComponent" x="400" y="300"/>
      <component type="RectComponent" width="100" height="100"/>
      <component type="PointerTargetTestComponent"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr float kGroundX = 600.0f;
        constexpr float kGroundY = 400.0f;
        constexpr uint8_t kMiddleButton = 2;

        /// A handler that answers every motion, as the holder of a drag does
        class MotionTaker final : public IUIInputHandler {
        public:
            bool OnMouseMotion(const SDL_MouseMotionEvent&) override {
                return true;
            }
            void OnPointerLeave(uint32_t /*which*/) override {
                ++leaves;
            }

            int leaves = 0;
        };

        class Recorder : public SubscriptionHolder {
        public:
            Recorder() {
                Subscribe<InputEvents::ActionEvent, &Recorder::OnAction>(this);
                Subscribe<SDLEvents::MouseButtonDownEvent, &Recorder::OnDown>(this);
                Subscribe<SDLEvents::MouseButtonUpEvent, &Recorder::OnUp>(this);
                Subscribe<SDLEvents::MouseMotionEvent, &Recorder::OnMotion>(this);
                Subscribe<SDLEvents::MouseWheelEvent, &Recorder::OnWheel>(this);
            }

            int actions = 0;
            int pads = 0;
            Vector<SDL_MouseButtonEvent> downs;
            Vector<SDL_MouseButtonEvent> ups;
            int motions = 0;
            int wheels = 0;

        private:
            void OnAction(const InputEvents::ActionEvent& event) {
                if (event.action == "Boxed"_intern) {
                    ++actions;
                } else if (event.action == "Padded"_intern) {
                    ++pads;
                }
            }
            void OnDown(const SDLEvents::MouseButtonDownEvent& event) {
                downs.push_back(event.button);
            }
            void OnUp(const SDLEvents::MouseButtonUpEvent& event) {
                ups.push_back(event.button);
            }
            void OnMotion(const SDLEvents::MouseMotionEvent&) {
                ++motions;
            }
            void OnWheel(const SDLEvents::MouseWheelEvent&) {
                ++wheels;
            }
        };

    }  // namespace

    class ViewportInputTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            ASSERT_NO_FATAL_FAILURE(LoadScene(kSceneXml));
            _manager->SetActiveScene("Main"_intern);
            ASSERT_TRUE(_canvas);
            _renderer->ClearCalls();
            _manager->DrawAll();  // the layout exists after one draw

            _sink = [this](const ViewportEditClickEvent& click) { _editClicks.push_back(click); };

            InputActions bindings;
            InputAxisRow& row = bindings._axes.emplace_back();
            row._axis = "ViewportTestLook"_intern;
            row._mouse = "x";
            CoreManager::GetInputMap().SetBindings(bindings);
        }

        void TearDown() override {
            CoreManager::GetCursorCapture().Reset();
            CoreManager::GetInputMap().ReleaseAll();
            CoreManager::GetInputMap().Reload();
            UISceneFixture::TearDown();
        }

        /// What the mouse axis reads in the game frame that follows @p frame
        float LookAfter(const ViewportPointerFrame& frame) {
            Send(frame, ViewportInputMode::Play);
            CoreManager::GetInputMap().LatchMouseMovement();
            return CoreManager::GetInputMap().GetAxis("ViewportTestLook"_intern);
        }

        // The pointer arrived at (x, y), over the image
        static ViewportPointerFrame At(float x, float y) {
            ViewportPointerFrame frame;
            frame.x = x;
            frame.y = y;
            frame.deltaX = 1.0f;
            frame.hovered = true;
            return frame;
        }

        static ViewportPointerFrame Press(float x, float y) {
            ViewportPointerFrame frame = At(x, y);
            frame.down[0] = true;
            frame.clicked[0] = true;
            frame.clicks[0] = 1;
            return frame;
        }

        static ViewportPointerFrame Release(float x, float y) {
            ViewportPointerFrame frame = At(x, y);
            frame.deltaX = 0.0f;
            frame.released[0] = true;
            return frame;
        }

        void Send(const ViewportPointerFrame& frame, ViewportInputMode mode, bool modifier = false) {
            _pointer.Forward(frame, mode, modifier, CoreManager::GetUIInput(), _sink);
        }

        void Click(float x, float y, ViewportInputMode mode, bool modifier = false) {
            Send(Press(x, y), mode, modifier);
            Send(Release(x, y), mode, modifier);
        }

        static constexpr float kBoxX = 200.0f;  // the middle of Box
        static constexpr float kBoxY = 140.0f;
        static constexpr float kPadX = 70.0f;  // the middle of Pad
        static constexpr float kPadY = 350.0f;
        static constexpr float kDialX = 450.0f;  // the middle of Dial
        static constexpr float kDialY = 350.0f;

        ViewportPointer _pointer;
        ViewportPointer::EditClickSink _sink;
        Vector<ViewportEditClickEvent> _editClicks;
        Recorder _recorder;
    };

    TEST(ViewportInputTargetTest, TheModifierFlipsTheMode) {
        EXPECT_EQ(ResolveTarget(ViewportInputMode::Play, false), ViewportInputTarget::Game);
        EXPECT_EQ(ResolveTarget(ViewportInputMode::Play, true), ViewportInputTarget::Editor);
        EXPECT_EQ(ResolveTarget(ViewportInputMode::Edit, false), ViewportInputTarget::Editor);
        EXPECT_EQ(ResolveTarget(ViewportInputMode::Edit, true), ViewportInputTarget::Game);
    }

    TEST(ViewportInputTargetTest, WhileTheScenesAreEditedTheModeIsEditWhateverWasChosen) {
        for (const ViewportInputMode chosen : {ViewportInputMode::Play, ViewportInputMode::Edit}) {
            EXPECT_EQ(EffectiveInputMode(chosen, true), ViewportInputMode::Edit);
            EXPECT_EQ(EffectiveInputMode(chosen, false), chosen);
        }
    }

    TEST(ViewportInputTargetTest, SelectionModifiersAreTheBitsOfTheKeysHeld) {
        EXPECT_EQ(SelectionModifiersOf(false, false), 0u);
        EXPECT_EQ(SelectionModifiersOf(true, false), kSelectionModifierCtrl);
        EXPECT_EQ(SelectionModifiersOf(false, true), kSelectionModifierShift);
        EXPECT_EQ(SelectionModifiersOf(true, true), kSelectionModifierCtrl | kSelectionModifierShift);
    }

    TEST(ViewportInputTargetTest, ADragNeedsToPassTheThresholdInOneAxisToBeABox) {
        EXPECT_FALSE(IsBoxSelectDrag(10.0f, 10.0f, 10.0f, 10.0f));
        EXPECT_FALSE(IsBoxSelectDrag(10.0f, 10.0f, 10.0f + kBoxSelectMinDrag - 1.0f, 10.0f - kBoxSelectMinDrag + 1.0f));
        EXPECT_TRUE(IsBoxSelectDrag(10.0f, 10.0f, 10.0f + kBoxSelectMinDrag, 10.0f));
        EXPECT_TRUE(IsBoxSelectDrag(10.0f, 10.0f, 10.0f, 10.0f - kBoxSelectMinDrag));
        EXPECT_TRUE(IsBoxSelectDrag(0.0f, 0.0f, 1.0f, 2.0f, 2.0f));
    }

    TEST_F(ViewportInputTest, AMouseOrPenMotionMovesTheMouseAxisInWindowUnitsWhileNoCaptureIsAsked) {
        ViewportPointerFrame frame = At(kGroundX, kGroundY);
        frame.deltaX = 5.0f;
        frame.moveX = 10.0f;
        EXPECT_FLOAT_EQ(LookAfter(frame), 10.0f);

        frame.source = ViewportPointerSource::Pen;
        EXPECT_FLOAT_EQ(LookAfter(frame), 10.0f);
        frame.source = ViewportPointerSource::Touch;
        EXPECT_FLOAT_EQ(LookAfter(frame), 0.0f);

        frame.source = ViewportPointerSource::Mouse;
        CoreManager::GetCursorCapture().Request(true);
        EXPECT_FLOAT_EQ(LookAfter(frame), 0.0f);
    }

    TEST_F(ViewportInputTest, AMotionAHandlerTakesMovesNoMouseAxisAndACapturedPointerLeavesTheHandler) {
        MotionTaker taker;
        CoreManager::GetUIInput().Register(taker, 100);

        ViewportPointerFrame frame = At(kGroundX, kGroundY);
        frame.moveX = 10.0f;
        EXPECT_FLOAT_EQ(LookAfter(frame), 0.0f);

        _pointer.PointAtNothing(CoreManager::GetUIInput());
        _pointer.PointAtNothing(CoreManager::GetUIInput());
        EXPECT_EQ(taker.leaves, 1);

        CoreManager::GetUIInput().Unregister(taker);
    }

    TEST_F(ViewportInputTest, PlayClickOnAButtonFiresItAndTheGameSeesNoPress) {
        Click(kBoxX, kBoxY, ViewportInputMode::Play);

        EXPECT_EQ(_recorder.actions, 1);
        EXPECT_TRUE(_recorder.downs.empty());
        EXPECT_TRUE(_editClicks.empty());
        EXPECT_FALSE(_pointer.IsGameHeld());
    }

    TEST_F(ViewportInputTest, PlayClickOnASceneTargetReachesItAndTheGameSeesNoPress) {
        Click(kPadX, kPadY, ViewportInputMode::Play);

        EXPECT_EQ(_recorder.pads, 1);
        EXPECT_TRUE(_recorder.downs.empty());
        EXPECT_TRUE(_recorder.ups.empty());
        EXPECT_TRUE(_editClicks.empty());
        EXPECT_FALSE(_pointer.IsGameHeld());
    }

    TEST_F(ViewportInputTest, EditClickOnASceneTargetGoesToTheEditorOnly) {
        Click(kPadX, kPadY, ViewportInputMode::Edit);

        EXPECT_EQ(_recorder.pads, 0);
        EXPECT_TRUE(_recorder.downs.empty());
        ASSERT_EQ(_editClicks.size(), 1u);
        EXPECT_EQ(_editClicks[0].x, kPadX);
        EXPECT_EQ(_editClicks[0].y, kPadY);
    }

    TEST_F(ViewportInputTest, PlayClickOnEmptyGroundReachesTheGameWithTheSameCoordinates) {
        Click(kGroundX, kGroundY, ViewportInputMode::Play);

        ASSERT_EQ(_recorder.downs.size(), 1u);
        EXPECT_EQ(_recorder.downs[0].x, kGroundX);
        EXPECT_EQ(_recorder.downs[0].y, kGroundY);
        EXPECT_EQ(_recorder.downs[0].button, SDL_BUTTON_LEFT);
        EXPECT_EQ(_recorder.downs[0].clicks, 1);
        EXPECT_TRUE(_recorder.downs[0].down);
        ASSERT_EQ(_recorder.ups.size(), 1u);
        EXPECT_EQ(_recorder.ups[0].x, kGroundX);
        EXPECT_EQ(_recorder.actions, 0);
        EXPECT_TRUE(_editClicks.empty());
    }

    TEST_F(ViewportInputTest, TheEditClickCarriesTheModifiersOfThePress) {
        ViewportPointerFrame press = Press(kBoxX, kBoxY);
        press.modifiers = kSelectionModifierCtrl | kSelectionModifierShift;
        Send(press, ViewportInputMode::Edit);
        Send(Release(kBoxX, kBoxY), ViewportInputMode::Edit);

        ASSERT_EQ(_editClicks.size(), 1u);
        EXPECT_EQ(_editClicks[0].modifiers, kSelectionModifierCtrl | kSelectionModifierShift);
    }

    TEST_F(ViewportInputTest, ATakenPressGetsNoEditClickAndItsReleaseStaysWithTheEditor) {
        // The viewport passes an empty sink for a press that a gizmo or a pan took
        _pointer.Forward(Press(kGroundX, kGroundY), ViewportInputMode::Edit, false, CoreManager::GetUIInput(), {});
        Send(Release(kGroundX, kGroundY), ViewportInputMode::Edit);

        EXPECT_TRUE(_editClicks.empty());
        EXPECT_TRUE(_recorder.downs.empty());
        EXPECT_TRUE(_recorder.ups.empty());
        EXPECT_FALSE(_pointer.IsGameHeld());
    }

    TEST_F(ViewportInputTest, EditGivesTheGameNothingAndTheSinkOneEditClick) {
        Send(At(kBoxX, kBoxY), ViewportInputMode::Edit);
        Click(kBoxX, kBoxY, ViewportInputMode::Edit);
        Click(kGroundX, kGroundY, ViewportInputMode::Edit);
        ViewportPointerFrame wheel = At(kGroundX, kGroundY);
        wheel.wheelY = 1.0f;
        Send(wheel, ViewportInputMode::Edit);

        EXPECT_EQ(_recorder.actions, 0);
        EXPECT_TRUE(_recorder.downs.empty());
        EXPECT_TRUE(_recorder.ups.empty());
        EXPECT_EQ(_recorder.motions, 0);
        EXPECT_EQ(_recorder.wheels, 0);
        ASSERT_EQ(_editClicks.size(), 2u);
        EXPECT_EQ(_editClicks[0].x, kBoxX);
        EXPECT_EQ(_editClicks[0].y, kBoxY);
        EXPECT_EQ(_editClicks[0].button, 0);
        EXPECT_EQ(_editClicks[1].x, kGroundX);
        EXPECT_EQ(_editClicks[1].y, kGroundY);
    }

    TEST_F(ViewportInputTest, EditClickOfAnotherButtonKeepsItsIndex) {
        ViewportPointerFrame frame = At(kGroundX, kGroundY);
        frame.down[kMiddleButton] = true;
        frame.clicked[kMiddleButton] = true;
        Send(frame, ViewportInputMode::Edit);

        ASSERT_EQ(_editClicks.size(), 1u);
        EXPECT_EQ(_editClicks[0].button, kMiddleButton);
    }

    TEST_F(ViewportInputTest, TheModifierSendsAPlayClickToTheEditorAndAnEditClickToTheGame) {
        Click(kBoxX, kBoxY, ViewportInputMode::Play, true);
        EXPECT_EQ(_recorder.actions, 0);
        EXPECT_TRUE(_recorder.downs.empty());
        EXPECT_EQ(_editClicks.size(), 1u);

        Click(kBoxX, kBoxY, ViewportInputMode::Edit, true);
        EXPECT_EQ(_recorder.actions, 1);
        EXPECT_EQ(_editClicks.size(), 1u);
    }

    TEST_F(ViewportInputTest, AGamePressStillReleasesAfterTheModeFlipped) {
        Send(Press(kBoxX, kBoxY), ViewportInputMode::Play);
        EXPECT_TRUE(_pointer.IsGameHeld());
        Send(Release(kBoxX, kBoxY), ViewportInputMode::Edit);

        EXPECT_EQ(_recorder.actions, 1);
        EXPECT_FALSE(_pointer.IsGameHeld());
        EXPECT_TRUE(_editClicks.empty());
    }

    TEST_F(ViewportInputTest, AnEditorPressIsNotReleasedToTheGameAfterTheModeFlipped) {
        Send(Press(kGroundX, kGroundY), ViewportInputMode::Edit);
        Send(Release(kGroundX, kGroundY), ViewportInputMode::Play);

        EXPECT_TRUE(_recorder.ups.empty());
        EXPECT_EQ(_editClicks.size(), 1u);
    }

    TEST_F(ViewportInputTest, APressAndItsReleaseInOneFrameAreBothSeen) {
        ViewportPointerFrame frame = Press(kBoxX, kBoxY);
        frame.released[0] = true;
        Send(frame, ViewportInputMode::Play);

        EXPECT_EQ(_recorder.actions, 1);
        EXPECT_FALSE(_pointer.IsGameHeld());
    }

    TEST_F(ViewportInputTest, AClickOfAPointerThatMovedInTheFrameOfTheReleaseStillClicks) {
        Send(Press(kBoxX, kBoxY), ViewportInputMode::Play);
        ViewportPointerFrame release = Release(kBoxX + 1.0f, kBoxY);
        release.deltaX = 1.0f;
        Send(release, ViewportInputMode::Play);

        EXPECT_EQ(_recorder.actions, 1);
    }

    TEST_F(ViewportInputTest, AGamePressIsFollowedOutsideTheImageAndResetForgetsIt) {
        Send(Press(kGroundX, kGroundY), ViewportInputMode::Play);
        ViewportPointerFrame outside = At(-50.0f, -50.0f);
        outside.hovered = false;
        outside.down[0] = true;
        const int motionsBefore = _recorder.motions;
        Send(outside, ViewportInputMode::Play);
        EXPECT_EQ(_recorder.motions, motionsBefore + 1);

        _pointer.Reset();
        EXPECT_FALSE(_pointer.IsGameHeld());
        Send(Release(kGroundX, kGroundY), ViewportInputMode::Play);
        EXPECT_TRUE(_recorder.ups.empty());
    }

    TEST_F(ViewportInputTest, AReleasedGamePressClicksNothingAndLeavesNothingHeld) {
        Send(Press(kBoxX, kBoxY), ViewportInputMode::Play);
        _pointer.Release(CoreManager::GetUIInput());
        Send(Release(kBoxX, kBoxY), ViewportInputMode::Play);
        EXPECT_EQ(_recorder.actions, 0);

        Send(Press(kGroundX, kGroundY), ViewportInputMode::Play);
        _pointer.Release(CoreManager::GetUIInput());
        EXPECT_FALSE(_pointer.IsGameHeld());
        ASSERT_EQ(_recorder.ups.size(), 1u);
        EXPECT_LT(_recorder.ups[0].x, 0.0f);
    }

    TEST_F(ViewportInputTest, ANotHoveredImageGetsNoPressAndNoWheel) {
        ViewportPointerFrame frame = Press(kGroundX, kGroundY);
        frame.hovered = false;
        frame.wheelY = 1.0f;
        Send(frame, ViewportInputMode::Play);

        EXPECT_TRUE(_recorder.downs.empty());
        EXPECT_EQ(_recorder.wheels, 0);
        EXPECT_FALSE(_pointer.IsGameHeld());
    }

    TEST_F(ViewportInputTest, WheelReachesTheGameInPlay) {
        ViewportPointerFrame frame = At(kGroundX, kGroundY);
        frame.wheelY = -1.0f;
        Send(frame, ViewportInputMode::Play);

        EXPECT_EQ(_recorder.wheels, 1);
    }

    TEST_F(ViewportInputTest, ATouchAndAPenKeepTheirWhich) {
        ViewportPointerFrame touch = Press(kGroundX, kGroundY);
        touch.source = ViewportPointerSource::Touch;
        Send(touch, ViewportInputMode::Play);
        ViewportPointerFrame pen = Press(kGroundX, kGroundY);
        pen.source = ViewportPointerSource::Pen;
        Send(pen, ViewportInputMode::Play);
        Send(Press(kGroundX, kGroundY), ViewportInputMode::Play);

        ASSERT_EQ(_recorder.downs.size(), 3u);
        EXPECT_EQ(_recorder.downs[0].which, SDL_TOUCH_MOUSEID);
        EXPECT_EQ(_recorder.downs[1].which, SDL_PEN_MOUSEID);
        EXPECT_EQ(_recorder.downs[2].which, 0u);
    }

    TEST_F(ViewportInputTest, ATouchSourceReachesAPointerTargetAsATouch) {
        TargetScript script;
        for (const auto& node : _manager->GetActiveScene()->GetRootNode().GetChildren()) {
            if (const auto dial = node->GetComponent<PointerTargetTestComponent>()) {
                dial->script = &script;
            }
        }

        ViewportPointerFrame touch = Press(kDialX, kDialY);
        touch.source = ViewportPointerSource::Touch;
        Send(touch, ViewportInputMode::Play);
        ViewportPointerFrame lift = Release(kDialX, kDialY);
        lift.source = ViewportPointerSource::Touch;
        Send(lift, ViewportInputMode::Play);
        Click(kDialX, kDialY, ViewportInputMode::Play);

        ASSERT_EQ(script.Count(TargetCall::Press), 2u);
        EXPECT_TRUE(script.log.front().event.touch);
        EXPECT_EQ(script.log.front().event.which, static_cast<uint32_t>(SDL_TOUCH_MOUSEID));
        EXPECT_EQ(script.Count(TargetCall::Release), 2u);
        EXPECT_FALSE(script.log.back().event.touch) << "the mouse is no touch";
        EXPECT_TRUE(_recorder.downs.empty());
    }

    TEST_F(ViewportInputTest, MotionCarriesTheHeldButtonsInItsState) {
        Vector<SDL_MouseMotionEvent> motions;
        struct MotionCatcher : SubscriptionHolder {
            explicit MotionCatcher(Vector<SDL_MouseMotionEvent>& out) : _out(out) {
                Subscribe<SDLEvents::MouseMotionEvent, &MotionCatcher::OnMotion>(this);
            }
            void OnMotion(const SDLEvents::MouseMotionEvent& event) {
                _out.push_back(event.motion);
            }
            Vector<SDL_MouseMotionEvent>& _out;
        } catcher(motions);

        Send(Press(kGroundX, kGroundY), ViewportInputMode::Play);
        ViewportPointerFrame drag = At(kGroundX + 5.0f, kGroundY);
        drag.down[0] = true;
        drag.deltaX = 5.0f;
        Send(drag, ViewportInputMode::Play);

        ASSERT_EQ(motions.size(), 2u);
        EXPECT_EQ(motions[1].x, kGroundX + 5.0f);
        EXPECT_EQ(motions[1].xrel, 5.0f);
        EXPECT_NE(motions[1].state & SDL_BUTTON_LMASK, 0u);
    }

    TEST_F(ViewportInputTest, AHeldBackTouchPressIsAnEditClickOnlyOnTheFrameOfTheTap) {
        ViewportPointerFrame press = Press(kBoxX, kBoxY);
        press.source = ViewportPointerSource::Touch;
        HoldBackTouchClick(press, false);
        Send(press, ViewportInputMode::Edit);
        EXPECT_TRUE(_editClicks.empty());

        ViewportPointerFrame release = Release(kBoxX, kBoxY);
        release.source = ViewportPointerSource::Touch;
        HoldBackTouchClick(release, true);
        Send(release, ViewportInputMode::Edit);

        ASSERT_EQ(_editClicks.size(), 1u);
        EXPECT_EQ(_editClicks[0].x, kBoxX);
        EXPECT_EQ(_editClicks[0].button, 0);
    }

    TEST_F(ViewportInputTest, HoldingBackATouchClickLeavesTheOtherButtonsAlone) {
        ViewportPointerFrame frame = At(kBoxX, kBoxY);
        frame.clicked[1] = true;
        frame.released[2] = true;

        HoldBackTouchClick(frame, false);

        EXPECT_TRUE(frame.clicked[1]);
        EXPECT_TRUE(frame.released[2]);
        EXPECT_FALSE(frame.clicked[0]);
        EXPECT_FALSE(frame.released[0]);
    }

}  // namespace BECore::Tests
