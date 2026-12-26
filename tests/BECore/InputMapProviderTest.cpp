#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/UIInput.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/PlayPause.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/RecordingTextHandler.h>
#include <Common/RecordingTextWindow.h>
#include <Common/UIInputEvents.h>
#include <CoreSDL/SDLEventsProvider.h>
#include <Events/SDLEvents.h>
#include <Events/SubscriptionHolder.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr SDL_WindowID kWindowId = 1;
        constexpr SDL_TouchID kScreenTouch = 77;
        constexpr SDL_JoystickID kPad = 7;

        void PushKey(SDL_Scancode scancode, bool down, bool repeat = false) {
            SDL_Event event{};
            event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            event.key.scancode = scancode;
            event.key.key = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, false);
            event.key.down = down;
            event.key.repeat = repeat;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
        }

        void PushMouse(bool down) {
            SDL_Event event{};
            event.button = Button(10.0f, 10.0f, down);
            event.button.which = 1;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
        }

        void PushMotion(uint32_t which, float dx, float dy) {
            SDL_Event event{};
            event.motion = Motion(10.0f, 10.0f);
            event.motion.type = SDL_EVENT_MOUSE_MOTION;
            event.motion.which = which;
            event.motion.xrel = dx;
            event.motion.yrel = dy;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
        }

        void PushFinger(SDL_EventType type, SDL_FingerID finger = 5, float x = 0.5f) {
            SDL_Event event{};
            event.type = type;
            event.tfinger.touchID = kScreenTouch;
            event.tfinger.fingerID = finger;
            event.tfinger.x = x;
            event.tfinger.y = 0.5f;
            event.tfinger.windowID = kWindowId;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
        }

        void PushPadButton(bool down) {
            SDL_Event event{};
            event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
            event.gbutton.which = kPad;
            event.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
            event.gbutton.down = down;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
        }

        void PushStick(Sint16 value) {
            SDL_Event event{};
            event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
            event.gaxis.which = kPad;
            event.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
            event.gaxis.value = value;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
        }

        void PushPadRemoved() {
            SDL_Event event{};
            event.type = SDL_EVENT_GAMEPAD_REMOVED;
            event.gdevice.which = kPad;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
        }

        class HeadlessWindow : public RecordingTextWindow {
        public:
            bool IsHeadless() const override {
                return true;
            }
        };

        /// A device without hardware that SDL reports and opens as any gamepad
        SDL_JoystickID AttachVirtualPad() {
            SDL_VirtualJoystickDesc desc;
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            return SDL_AttachVirtualJoystick(&desc);
        }

        void PushWheel() {
            SDL_Event event{};
            event.type = SDL_EVENT_MOUSE_WHEEL;
            event.wheel.which = 1;
            event.wheel.y = 1.0f;
            event.wheel.mouse_x = 10.0f;
            event.wheel.mouse_y = 10.0f;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
        }

        void PushWindowEvent(SDL_EventType type) {
            SDL_Event event{};
            event.type = type;
            event.window.windowID = kWindowId;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
        }

        /// What is on the output and nothing off it: takes every event there, as an element of the HUD under the cursor does
        class HudElement : public IUIInputHandler {
        public:
            HudElement() {
                CoreManager::GetUIInput().Register(*this, 0);
            }

            ~HudElement() override {
                CoreManager::GetUIInput().Unregister(*this);
            }

            HudElement(const HudElement&) = delete;
            HudElement& operator=(const HudElement&) = delete;

            bool ContainsPoint(float x, float y) const override {
                return x >= 0.0f && y >= 0.0f;
            }

            bool OnMouseButtonDown(const SDL_MouseButtonEvent&) override {
                ++presses;
                return true;
            }

            bool OnMouseButtonUp(const SDL_MouseButtonEvent&) override {
                ++releases;
                return true;
            }

            bool OnMouseMotion(const SDL_MouseMotionEvent&) override {
                ++motions;
                return true;
            }

            bool OnMouseWheel(const SDL_MouseWheelEvent&) override {
                ++wheels;
                return true;
            }

            void OnPointerLeave(uint32_t) override {
                ++leaves;
            }

            int presses = 0;
            int releases = 0;
            int motions = 0;
            int wheels = 0;
            int leaves = 0;
        };

        /// Takes every press
        class Shield : public IUIInputHandler {
        public:
            Shield() {
                CoreManager::GetUIInput().Register(*this, 0);
            }

            ~Shield() override {
                CoreManager::GetUIInput().Unregister(*this);
            }

            Shield(const Shield&) = delete;
            Shield& operator=(const Shield&) = delete;

            bool OnMouseButtonDown(const SDL_MouseButtonEvent&) override {
                return true;
            }

            bool OnMouseMotion(const SDL_MouseMotionEvent&) override {
                return true;
            }
        };

        // A stick over the left half of the output, its base centred there, and a button over the right half
        constexpr const char* kTouchScreenXml = R"(
<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Hud"><components>
  <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
    <elements>
      <element type="UIElement" name="Stick" anchorMin="0,0" anchorMax="0.5,1">
        <components><component type="UITouchStickComponent" axisX="Move"/></components>
      </element>
      <element type="UIElement" name="Jump" anchorMin="0.5,0" anchorMax="1,1">
        <components><component type="UITouchButtonComponent" action="Jump"/></components>
      </element>
    </elements>
  </component>
</components></node></nodes></scene></scenes></SceneManager>)";

        // The same with a look area in place of the button
        constexpr const char* kLookScreenXml = R"(
<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Hud"><components>
  <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
    <elements>
      <element type="UIElement" name="Stick" anchorMin="0,0" anchorMax="0.5,1">
        <components><component type="UITouchStickComponent" axisX="Move"/></components>
      </element>
      <element type="UIElement" name="Look" anchorMin="0.5,0" anchorMax="1,1">
        <components><component type="UITouchLookComponent"/></components>
      </element>
    </elements>
  </component>
</components></node></nodes></scene></scenes></SceneManager>)";

        /// What the map said when the raw key event arrived
        class KeyDownProbe : public SubscriptionHolder {
        public:
            KeyDownProbe() {
                Subscribe<SDLEvents::KeyDownEvent, &KeyDownProbe::OnKeyDown>(this);
            }

            int keyDowns = 0;
            bool jumpWasDown = false;

        private:
            void OnKeyDown() {
                ++keyDowns;
                jumpWasDown = CoreManager::GetInputMap().IsDown("Jump"_intern);
            }
        };

    }  // namespace

    /// The window's events through the provider to the global map, whose bindings here are Space, the left mouse button and the pad's south button for
    /// Jump, the left stick for Move and the mouse's sideways movement for Look
    class InputMapProviderTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            ASSERT_TRUE(SDL_Init(SDL_INIT_EVENTS));
            SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
            ASSERT_TRUE(_provider.Initialize());
            CoreManager::GetMainWindowManager().SetMainWindow(New<RecordingTextWindow>());

            InputActions bindings;
            bindings._actions.resize(3);
            bindings._actions[0]._action = "Jump"_intern;
            bindings._actions[0]._key = "Space";
            bindings._actions[1]._action = "Jump"_intern;
            bindings._actions[1]._mouse = "left";
            bindings._actions[2]._action = "Jump"_intern;
            bindings._actions[2]._button = "a";
            bindings._axes.resize(2);
            bindings._axes[0]._axis = "Move"_intern;
            bindings._axes[0]._gamepadAxis = "leftx";
            bindings._axes[1]._axis = "Look"_intern;
            bindings._axes[1]._mouse = "x";
            Map().SetBindings(bindings);
        }

        void TearDown() override {
            _provider.Destroy();
            CoreManager::GetUIInput().GetTextInput().Release(_field);
            CoreManager::GetPause().SetPaused(false);
            CoreManager::GetPlaySession().Reset();  // the cursor capture with it
            CoreManager::GetMainWindowManager().SetMainWindow(IntrusivePtr<IMainWindow>());
            if (ImGui::GetCurrentContext() != nullptr) {
                ImGui::DestroyContext();
            }
            Map().Reload();
            SDL_Quit();
        }

        static InputMap& Map() {
            return CoreManager::GetInputMap();
        }

        bool IsJumpDown() {
            _provider.ProcessEvents();
            return Map().IsDown("Jump"_intern);
        }

        float Move() {
            _provider.ProcessEvents();
            return Map().GetAxis("Move"_intern);
        }

        /// What one game frame reads after the events that wait
        float Look() {
            _provider.ProcessEvents();
            Map().LatchMouseMovement();
            return Map().GetAxis("Look"_intern);
        }

        SDLEventsProvider _provider;
        RecordingTextHandler _field;
    };

    TEST_F(InputMapProviderTest, AKeyPressesItsActionBeforeTheKeyEventAndReleasesIt) {
        ActionLog actions;
        const KeyDownProbe probe;

        ASSERT_NO_FATAL_FAILURE(PushKey(SDL_SCANCODE_SPACE, true));
        EXPECT_TRUE(IsJumpDown());
        EXPECT_TRUE(probe.jumpWasDown);
        ASSERT_NO_FATAL_FAILURE(PushKey(SDL_SCANCODE_SPACE, true, true));
        EXPECT_TRUE(IsJumpDown());
        EXPECT_EQ(probe.keyDowns, 2);
        EXPECT_EQ(actions.Count("Jump"), 1u);
        ASSERT_NO_FATAL_FAILURE(PushKey(SDL_SCANCODE_SPACE, false));
        EXPECT_FALSE(IsJumpDown());
    }

    TEST_F(InputMapProviderTest, ARepeatPressesNothingAfterAReleaseAll) {
        Map().ReleaseAll();
        ASSERT_NO_FATAL_FAILURE(PushKey(SDL_SCANCODE_SPACE, true, true));
        EXPECT_FALSE(IsJumpDown());
    }

    TEST_F(InputMapProviderTest, APausedOrEditedGameGetsNoPress) {
        const auto pressAll = [this] {
            PushKey(SDL_SCANCODE_SPACE, true);
            PushMouse(true);
            PushFinger(SDL_EVENT_FINGER_DOWN);
            const bool down = IsJumpDown();
            PushKey(SDL_SCANCODE_SPACE, false);
            PushMouse(false);
            PushFinger(SDL_EVENT_FINGER_UP);
            _provider.ProcessEvents();
            return down;
        };
        ActionLog actions;

        CoreManager::GetPause().SetPaused(true);
        EXPECT_FALSE(pressAll());
        CoreManager::GetPause().SetPaused(false);
        CoreManager::GetPlaySession().BeginEditing();
        EXPECT_FALSE(pressAll());
        EXPECT_EQ(actions.Total(), 0u);
    }

    TEST_F(InputMapProviderTest, AReleaseThatTheGatesKeepFromTheGameStillReleases) {
        const auto press = {+[] { PushKey(SDL_SCANCODE_SPACE, true); }, +[] { PushMouse(true); }, +[] { PushFinger(SDL_EVENT_FINGER_DOWN); }};
        const auto release = {+[] { PushKey(SDL_SCANCODE_SPACE, false); }, +[] { PushMouse(false); }, +[] { PushFinger(SDL_EVENT_FINGER_UP); }};
        ImGui::CreateContext();
        for (size_t i = 0; i < press.size(); ++i) {
            for (const bool captured : {false, true}) {
                press.begin()[i]();
                ASSERT_TRUE(IsJumpDown()) << i;

                ImGui::GetIO().WantCaptureKeyboard = captured;
                ImGui::GetIO().WantCaptureMouse = captured;
                CoreManager::GetPause().SetPaused(!captured);
                release.begin()[i]();
                EXPECT_FALSE(IsJumpDown()) << i << (captured ? " under ImGui" : " in a pause");

                ImGui::GetIO().WantCaptureKeyboard = false;
                ImGui::GetIO().WantCaptureMouse = false;
                CoreManager::GetPause().SetPaused(false);
            }
        }
    }

    TEST_F(InputMapProviderTest, TheReleaseOfASynthesizedTouchReleasesTheViewportsPressAndNoOtherHolder) {
        // The editor viewport presses through UIInput with the id of the synthesized touch, whose SDL events the provider drops as a finger's duplicate
        SDL_MouseButtonEvent touch = Button(10.0f, 10.0f, true);
        touch.which = SDL_TOUCH_MOUSEID;
        CoreManager::GetUIInput().DispatchMouseButtonDown(touch);
        ASSERT_TRUE(Map().IsDown("Jump"_intern));
        SDL_Event up{};
        up.button = Button(10.0f, 10.0f, false);
        up.button.which = SDL_TOUCH_MOUSEID;
        ASSERT_TRUE(SDL_PushEvent(&up)) << SDL_GetError();
        EXPECT_FALSE(IsJumpDown());

        ASSERT_NO_FATAL_FAILURE(PushMouse(true));
        ASSERT_TRUE(IsJumpDown());
        ASSERT_TRUE(SDL_PushEvent(&up)) << SDL_GetError();
        EXPECT_TRUE(IsJumpDown());
    }

    TEST_F(InputMapProviderTest, AKeyTheTextFieldTakesPressesNothing) {
        CoreManager::GetUIInput().GetTextInput().Focus(_field);
        const KeyDownProbe probe;

        ASSERT_NO_FATAL_FAILURE(PushKey(SDL_SCANCODE_SPACE, true));
        EXPECT_FALSE(IsJumpDown());
        EXPECT_EQ(probe.keyDowns, 0);
    }

    TEST_F(InputMapProviderTest, OnlyAClickNobodyTakesPressesAMouseBinding) {
        {
            const Shield shield;
            ASSERT_NO_FATAL_FAILURE(PushMouse(true));
            EXPECT_FALSE(IsJumpDown());
            ASSERT_NO_FATAL_FAILURE(PushMouse(false));
            _provider.ProcessEvents();
        }
        ASSERT_NO_FATAL_FAILURE(PushMouse(true));
        EXPECT_TRUE(IsJumpDown());
        // The release reaches the map also when a handler takes it
        const Shield late;
        ASSERT_NO_FATAL_FAILURE(PushMouse(false));
        EXPECT_FALSE(IsJumpDown());
    }

    TEST_F(InputMapProviderTest, MouseMotionFeedsItsAxisInWindowUnits) {
        // The window has a pixel density of 2, which the positions of the UI take and the movement does not
        ASSERT_NO_FATAL_FAILURE(PushMotion(1, 6.0f, 0.0f));
        ASSERT_NO_FATAL_FAILURE(PushMotion(SDL_PEN_MOUSEID, 1.0f, 0.0f));
        EXPECT_FLOAT_EQ(Look(), 7.0f);
    }

    TEST_F(InputMapProviderTest, MotionOfAGatedGameAFingerOrOverTheUiFeedsNoAxis) {
        CoreManager::GetPause().SetPaused(true);
        ASSERT_NO_FATAL_FAILURE(PushMotion(1, 6.0f, 0.0f));
        _provider.ProcessEvents();
        CoreManager::GetPause().SetPaused(false);
        EXPECT_FLOAT_EQ(Look(), 0.0f) << "paused";

        {
            const Shield shield;
            ASSERT_NO_FATAL_FAILURE(PushMotion(1, 6.0f, 0.0f));
            EXPECT_FLOAT_EQ(Look(), 0.0f) << "taken by the UI";
        }

        ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_DOWN));
        ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_MOTION));
        ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_UP));
        EXPECT_FLOAT_EQ(Look(), 0.0f) << "a finger";

        // Without finger events the synthesized mouse reaches the UI, and is a finger all the same
        SDL_SetEventEnabled(SDL_EVENT_FINGER_MOTION, false);
        ASSERT_NO_FATAL_FAILURE(PushMotion(SDL_TOUCH_MOUSEID, 6.0f, 0.0f));
        EXPECT_FLOAT_EQ(Look(), 0.0f) << "a synthesized touch";
        SDL_SetEventEnabled(SDL_EVENT_FINGER_MOTION, true);
    }

    TEST_F(InputMapProviderTest, ACapturedMouseMovesItsAxisPastImGuiAndTheUi) {
        HudElement hud;
        ImGui::CreateContext();
        ImGui::GetIO().WantCaptureMouse = true;
        CoreManager::GetCursorCapture().Request(true);

        ASSERT_NO_FATAL_FAILURE(PushMotion(1, 6.0f, 0.0f));
        EXPECT_FLOAT_EQ(Look(), 6.0f);
        EXPECT_EQ(hud.motions, 0);
        ASSERT_NO_FATAL_FAILURE(PushMotion(SDL_TOUCH_MOUSEID, 6.0f, 0.0f));
        EXPECT_FLOAT_EQ(Look(), 0.0f) << "a finger never moves a mouse axis";
    }

    TEST_F(InputMapProviderTest, AClickOfACapturedCursorReachesTheBindingsAndNoElement) {
        HudElement hud;
        ImGui::CreateContext();
        ImGui::GetIO().WantCaptureMouse = true;
        CoreManager::GetCursorCapture().Request(true);

        ASSERT_NO_FATAL_FAILURE(PushMouse(true));
        EXPECT_TRUE(IsJumpDown());
        ASSERT_NO_FATAL_FAILURE(PushMouse(false));
        ASSERT_NO_FATAL_FAILURE(PushWheel());
        EXPECT_FALSE(IsJumpDown());
        EXPECT_EQ(hud.presses + hud.releases + hud.wheels, 0);
    }

    TEST_F(InputMapProviderTest, APressBegunBeforeTheCaptureStillGetsItsRelease) {
        HudElement hud;
        ASSERT_NO_FATAL_FAILURE(PushMouse(true));
        _provider.ProcessEvents();
        ASSERT_EQ(hud.presses, 1);

        CoreManager::GetCursorCapture().Request(true);
        ASSERT_NO_FATAL_FAILURE(PushMouse(false));
        _provider.ProcessEvents();

        EXPECT_EQ(hud.releases, 1);
    }

    TEST_F(InputMapProviderTest, TheCaptureEndsTheHoverOfTheElementUnderTheCursor) {
        HudElement hud;
        ASSERT_NO_FATAL_FAILURE(PushMotion(1, 0.0f, 0.0f));
        _provider.ProcessEvents();

        CoreManager::GetCursorCapture().Request(true);
        _provider.ProcessEvents();
        _provider.ProcessEvents();

        EXPECT_EQ(hud.leaves, 1);
    }

    TEST_F(InputMapProviderTest, TheViewStandsWhileARequestedCaptureIsNotInEffect) {
        CursorCapture& capture = CoreManager::GetCursorCapture();
        capture.Request(true);
        capture.SetGranted(false);
        ASSERT_NO_FATAL_FAILURE(PushMotion(1, 6.0f, 0.0f));
        EXPECT_FLOAT_EQ(Look(), 0.0f);

        // Without a request the movement is a drag to look around, and the UI's own when it takes it
        capture.Request(false);
        ASSERT_NO_FATAL_FAILURE(PushMotion(1, 6.0f, 0.0f));
        EXPECT_FLOAT_EQ(Look(), 6.0f);
    }

    TEST_F(InputMapProviderTest, AWindowWithoutTheFocusHoldsNoCursor) {
        CursorCapture& capture = CoreManager::GetCursorCapture();
        capture.Request(true);

        ASSERT_NO_FATAL_FAILURE(PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_LOST));
        _provider.ProcessEvents();
        EXPECT_FALSE(capture.IsInEffect());
        ASSERT_NO_FATAL_FAILURE(PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_GAINED));
        _provider.ProcessEvents();
        EXPECT_TRUE(capture.IsInEffect());
    }

    TEST_F(InputMapProviderTest, AnInjectedClickPressesThroughAPauseAndNotWhileTheScenesAreEdited) {
        CoreManager::GetPause().SetPaused(true);
        PressLeftAt(10.0f, 10.0f);
        EXPECT_TRUE(Map().IsDown("Jump"_intern));
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(10.0f, 10.0f, false));

        CoreManager::GetPlaySession().BeginEditing();
        PressLeftAt(10.0f, 10.0f);
        EXPECT_FALSE(Map().IsDown("Jump"_intern));
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(10.0f, 10.0f, false));
    }

    TEST_F(InputMapProviderTest, AStopReleasesWhatTheGameHeld) {
        CoreManager::GetPlaySession().BeginEditing();
        CoreManager::GetPlaySession().Play(true);
        ASSERT_NO_FATAL_FAILURE(PushKey(SDL_SCANCODE_SPACE, true));
        ASSERT_TRUE(IsJumpDown());

        CoreManager::GetPlaySession().Stop();

        EXPECT_FALSE(Map().IsAnyHeld());
    }

    TEST_F(InputMapProviderTest, AGamepadButtonAndStickDriveTheMap) {
        ActionLog actions;

        ASSERT_NO_FATAL_FAILURE(PushPadButton(true));
        EXPECT_TRUE(IsJumpDown());
        EXPECT_EQ(actions.Count("Jump"), 1u);
        ASSERT_NO_FATAL_FAILURE(PushPadButton(false));
        EXPECT_FALSE(IsJumpDown());

        ASSERT_NO_FATAL_FAILURE(PushStick(SDL_JOYSTICK_AXIS_MAX));
        EXPECT_FLOAT_EQ(Move(), 1.0f);
        ASSERT_NO_FATAL_FAILURE(PushStick(SDL_JOYSTICK_AXIS_MIN));
        EXPECT_FLOAT_EQ(Move(), -1.0f);
        ASSERT_NO_FATAL_FAILURE(PushStick(0));
        EXPECT_FLOAT_EQ(Move(), 0.0f);
    }

    TEST_F(InputMapProviderTest, ARemovedGamepadReleasesWhatItHeld) {
        ASSERT_NO_FATAL_FAILURE(PushPadButton(true));
        ASSERT_NO_FATAL_FAILURE(PushStick(SDL_JOYSTICK_AXIS_MAX));
        ASSERT_TRUE(IsJumpDown());

        ASSERT_NO_FATAL_FAILURE(PushPadRemoved());
        _provider.ProcessEvents();

        EXPECT_FALSE(Map().IsAnyHeld());
    }

    TEST_F(InputMapProviderTest, APausedOrEditedGameGetsNoGamepadInputAndNothingStaysHeld) {
        ActionLog actions;
        for (const bool edited : {false, true}) {
            ASSERT_NO_FATAL_FAILURE(PushPadButton(true));
            ASSERT_NO_FATAL_FAILURE(PushStick(SDL_JOYSTICK_AXIS_MAX));
            ASSERT_TRUE(IsJumpDown());

            if (edited) {
                CoreManager::GetPlaySession().BeginEditing();
            } else {
                CoreManager::GetPause().SetPaused(true);
            }
            // The stick has not come to rest: the deflection it reports now is dropped, and the one before with it
            ASSERT_NO_FATAL_FAILURE(PushPadButton(false));
            ASSERT_NO_FATAL_FAILURE(PushStick(SDL_JOYSTICK_AXIS_MAX / 2));
            _provider.ProcessEvents();
            EXPECT_FALSE(Map().IsAnyHeld()) << edited;

            ASSERT_NO_FATAL_FAILURE(PushPadButton(true));
            EXPECT_FALSE(IsJumpDown()) << edited;
            ASSERT_NO_FATAL_FAILURE(PushPadButton(false));
            _provider.ProcessEvents();
            CoreManager::GetPause().SetPaused(false);
            CoreManager::GetPlaySession().Reset();
        }
        EXPECT_EQ(actions.Count("Jump"), 2u) << "the presses before the gates";
    }

    TEST_F(InputMapProviderTest, ImGuisCaptureDoesNotGateAGamepad) {
        ImGui::CreateContext();
        ImGui::GetIO().WantCaptureKeyboard = true;
        ImGui::GetIO().WantCaptureMouse = true;

        ASSERT_NO_FATAL_FAILURE(PushPadButton(true));
        ASSERT_NO_FATAL_FAILURE(PushStick(SDL_JOYSTICK_AXIS_MAX));

        EXPECT_TRUE(IsJumpDown());
        EXPECT_FLOAT_EQ(Move(), 1.0f);
    }

    TEST_F(InputMapProviderTest, AButtonAndAPushedStickEndTheIdleTimeAndARestingStickDoesNot) {
        FrameDemand& demand = CoreManager::GetFrameDemand();
        const auto isIdleAfter = [this, &demand](auto push) {
            demand.Reset();
            demand.Configure({.mode = FramePacingMode::OnDemand, .idleSeconds = 60.0});
            const auto now = std::chrono::steady_clock::now();
            static_cast<void>(demand.Plan(now - std::chrono::hours(1), {}));
            static_cast<void>(demand.Plan(now, {}));
            push();
            _provider.ProcessEvents();
            return demand.IsDecorativeHeld();
        };

        EXPECT_TRUE(isIdleAfter([] { PushStick(2000); }));
        EXPECT_FALSE(isIdleAfter([] { PushStick(SDL_JOYSTICK_AXIS_MIN); }));
        EXPECT_FALSE(isIdleAfter([] { PushPadButton(true); }));
        demand.Reset();
    }

    TEST_F(InputMapProviderTest, AWarmGamepadEventAllocatesNothing) {
        const auto pushRound = [] {
            PushPadButton(true);
            PushStick(SDL_JOYSTICK_AXIS_MAX);
            PushStick(0);
            PushPadButton(false);
        };
        pushRound();
        _provider.ProcessEvents();

        pushRound();
        ExpectNoAllocations([this] { _provider.ProcessEvents(); });
    }

    TEST_F(InputMapProviderTest, AWindowOnScreenStartsTheGamepadSubsystemAndAHeadlessOneDoesNot) {
        EXPECT_EQ(SDL_WasInit(SDL_INIT_GAMEPAD), 0u) << "no window yet when the fixture's provider started";

        _provider.Destroy();
        CoreManager::GetMainWindowManager().SetMainWindow(New<HeadlessWindow>());
        ASSERT_TRUE(_provider.Initialize());
        EXPECT_EQ(SDL_WasInit(SDL_INIT_GAMEPAD), 0u);

        _provider.Destroy();
        CoreManager::GetMainWindowManager().SetMainWindow(New<RecordingTextWindow>());
        ASSERT_TRUE(_provider.Initialize());
        EXPECT_NE(SDL_WasInit(SDL_INIT_GAMEPAD), 0u);

        _provider.Destroy();
        EXPECT_EQ(SDL_WasInit(SDL_INIT_GAMEPAD), 0u);
    }

    TEST_F(InputMapProviderTest, AGamepadThatIsPluggedInIsOpenedAndOneThatIsPulledOutIsClosedAndReleased) {
        _provider.Destroy();
        ASSERT_TRUE(_provider.Initialize());
        // Plugged in during a pause: it has to speak once the pause ends
        CoreManager::GetPause().SetPaused(true);
        const SDL_JoystickID pad = AttachVirtualPad();
        ASSERT_NE(pad, 0u) << SDL_GetError();
        _provider.ProcessEvents();
        ASSERT_NE(SDL_GetGamepadFromID(pad), nullptr);
        CoreManager::GetPause().SetPaused(false);

        ASSERT_TRUE(SDL_SetJoystickVirtualButton(SDL_GetJoystickFromID(pad), SDL_GAMEPAD_BUTTON_SOUTH, true)) << SDL_GetError();
        EXPECT_TRUE(IsJumpDown());

        ASSERT_TRUE(SDL_DetachVirtualJoystick(pad)) << SDL_GetError();
        EXPECT_FALSE(IsJumpDown());
        EXPECT_EQ(SDL_GetGamepadFromID(pad), nullptr);
    }

    TEST_F(InputMapProviderTest, ACancelledFingerLetsGoOfTheStickAndTheButtonItHeld) {
        auto renderer = New<RecordingRenderer>();
        renderer->width = 1600.0f;
        renderer->height = 1200.0f;
        CoreManager::GetRendererManager().SetRenderer(renderer);
        {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kTouchScreenXml));
            auto scenes = New<SceneManager>();
            scenes->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            scenes->Initialize();
            scenes->DrawAll();

            ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_DOWN, 1, 0.4f));
            ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_DOWN, 2, 0.75f));
            EXPECT_GT(Move(), 0.0f);
            EXPECT_TRUE(IsJumpDown());

            ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_CANCELED, 1, 0.4f));
            ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_CANCELED, 2, 0.75f));
            EXPECT_EQ(Move(), 0.0f);
            EXPECT_FALSE(IsJumpDown());
            EXPECT_FALSE(Map().IsAnyHeld());
        }
        CoreManager::GetRendererManager().SetRenderer({});
    }

    TEST_F(InputMapProviderTest, AFingerDragOnALookAreaFeedsTheMouseAxisWhileAnotherHoldsAStick) {
        auto renderer = New<RecordingRenderer>();
        renderer->width = 1600.0f;
        renderer->height = 1200.0f;
        CoreManager::GetRendererManager().SetRenderer(renderer);
        {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kLookScreenXml));
            auto scenes = New<SceneManager>();
            scenes->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            scenes->Initialize();
            scenes->DrawAll();
            Look();  // what an earlier case of the process moved

            ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_DOWN, 1, 0.4f));
            ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_DOWN, 2, 0.75f));
            EXPECT_EQ(Look(), 0.0f);
            ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_MOTION, 1, 0.1f));
            ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_MOTION, 2, 0.875f));
            EXPECT_FLOAT_EQ(Look(), 100.0f) << "an eighth of the window in canvas units, which are two of its pixels at this density";
            EXPECT_LT(Move(), 0.0f) << "the stick keeps its finger";

            CoreManager::GetPause().SetPaused(true);
            ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_MOTION, 2, 0.75f));
            _provider.ProcessEvents();
            CoreManager::GetPause().SetPaused(false);
            EXPECT_EQ(Look(), 0.0f) << "paused";

            ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_UP, 1, 0.1f));
            ASSERT_NO_FATAL_FAILURE(PushFinger(SDL_EVENT_FINGER_UP, 2, 0.75f));
            _provider.ProcessEvents();
            Look();
        }
        CoreManager::GetRendererManager().SetRenderer({});
    }

}  // namespace BECore::Tests
