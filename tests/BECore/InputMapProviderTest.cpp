#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/UIInput.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/Time/PlayPause.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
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

        void PushFinger(SDL_EventType type) {
            SDL_Event event{};
            event.type = type;
            event.tfinger.touchID = kScreenTouch;
            event.tfinger.fingerID = 5;
            event.tfinger.x = 0.5f;
            event.tfinger.y = 0.5f;
            event.tfinger.windowID = kWindowId;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
        }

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
        };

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

    /// The window's events through the provider to the global map, whose bindings here are Space and the left mouse button for Jump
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
            bindings._actions.resize(2);
            bindings._actions[0]._action = "Jump"_intern;
            bindings._actions[0]._key = "Space";
            bindings._actions[1]._action = "Jump"_intern;
            bindings._actions[1]._mouse = "left";
            Map().SetBindings(bindings);
        }

        void TearDown() override {
            _provider.Destroy();
            CoreManager::GetUIInput().GetTextInput().Release(_field);
            CoreManager::GetPause().SetPaused(false);
            CoreManager::GetPlaySession().Reset();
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

}  // namespace BECore::Tests
