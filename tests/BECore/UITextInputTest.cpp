#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <Common/Printers.h>
#include <Common/RecordingTextHandler.h>
#include <Events/ClipboardEvents.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr float kDensity = 2.0f;

        /// A window of a Retina display that keeps what it was asked of its text input
        class TextWindow : public IMainWindow {
        public:
            bool Initialize(StringView /*configPath*/) override {
                return true;
            }

            void Destroy() override {}

            bool IsValid() const override {
                return true;
            }

            int GetWidth() const override {
                return 800;
            }

            int GetHeight() const override {
                return 600;
            }

            float GetPixelDensity() const override {
                return kDensity;
            }

            void StartTextInput(const TextInputRequest& request) override {
                starts.push_back(request);
                active = true;
            }

            void StopTextInput() override {
                ++stops;
                active = false;
            }

            [[nodiscard]] bool IsTextInputActive() const override {
                return active;
            }

            Vector<TextInputRequest> starts;
            int stops = 0;
            bool active = false;
        };

        /// A window that takes no text: the defaults of IMainWindow
        class PlainWindow : public IMainWindow {
        public:
            bool Initialize(StringView /*configPath*/) override {
                return true;
            }

            void Destroy() override {}

            bool IsValid() const override {
                return true;
            }

            int GetWidth() const override {
                return 800;
            }

            int GetHeight() const override {
                return 600;
            }
        };

        /// Takes every press and, when told to, gives the text focus to a field or claims the press for it, as a canvas does
        class PressedPlace : public IUIInputHandler {
        public:
            bool OnMouseButtonDown(const SDL_MouseButtonEvent& /*event*/) override {
                if (focuses != nullptr) {
                    input->Focus(*focuses);
                }
                if (claims != nullptr) {
                    input->Claim(*claims);
                }
                return true;
            }

            UITextInput* input = nullptr;
            IUITextHandler* focuses = nullptr;
            const IUITextHandler* claims = nullptr;
        };

        SDL_MouseButtonEvent Press(uint8_t button = SDL_BUTTON_LEFT) {
            SDL_MouseButtonEvent event{};
            event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            event.button = button;
            event.down = true;
            event.x = 1.0f;
            event.y = 1.0f;
            return event;
        }

    }  // namespace

    class UITextInputTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _window = New<TextWindow>();
            CoreManager::GetMainWindowManager().SetMainWindow(_window);
        }

        void TearDown() override {
            CoreManager::GetMainWindowManager().SetMainWindow(IntrusivePtr<IMainWindow>());
            if (ImGui::GetCurrentContext() != nullptr) {
                ImGui::DestroyContext();
            }
        }

        IntrusivePtr<TextWindow> _window;
        RecordingTextHandler _name;
        RecordingTextHandler _code;
        UIInput _input;
        UITextInput& _text = _input.GetTextInput();
    };

    TEST_F(UITextInputTest, WithNoFocusNothingIsTakenFromTheGame) {
        EXPECT_FALSE(_text.DispatchText("a"));
        EXPECT_FALSE(_text.DispatchTextEditing("a"));
        EXPECT_FALSE(_text.DispatchKeyDown(SDLK_A, SDL_KMOD_NONE, false));
        _text.Update();
        _text.Blur();
        EXPECT_TRUE(_window->starts.empty());
        EXPECT_EQ(_window->stops, 0);
    }

    TEST_F(UITextInputTest, AFocusAsksTheWindowForTextInputInWindowUnits) {
        _name.request = TextInputRequest{Rect(10.0f, 20.0f, 100.0f, 30.0f), true};
        _text.Focus(_name);

        ASSERT_EQ(_window->starts.size(), 1u);
        EXPECT_TRUE(_window->starts[0] == (TextInputRequest{Rect(5.0f, 10.0f, 50.0f, 15.0f), true}));
    }

    TEST_F(UITextInputTest, TypedTextCompositionAndKeysGoToTheHolder) {
        _text.Focus(_name);

        EXPECT_TRUE(_text.DispatchText("ab"));
        EXPECT_TRUE(_text.DispatchTextEditing("c"));
        EXPECT_TRUE(_text.DispatchKeyDown(SDLK_BACKSPACE, SDL_KMOD_NONE, false));

        EXPECT_EQ(_name.texts, (Vector<String>{"ab"}));
        EXPECT_EQ(_name.compositions, (Vector<String>{"c"}));
        EXPECT_EQ(_name.keys, (Vector<SDL_Keycode>{SDLK_BACKSPACE}));
    }

    TEST_F(UITextInputTest, AnotherHolderReplacesTheOldOneAndTheSameOneAgainChangesNothing) {
        _text.Focus(_name);
        _text.Focus(_name);
        EXPECT_EQ(_name.losses, 0);
        EXPECT_EQ(_window->starts.size(), 1u);

        _text.Focus(_code);
        EXPECT_EQ(_name.losses, 1);
        EXPECT_TRUE(_text.IsFocused(_code));
        EXPECT_TRUE(_window->active);

        _text.Blur();
        EXPECT_EQ(_code.losses, 1);
        EXPECT_FALSE(_text.HasFocus());
        EXPECT_FALSE(_window->active);
    }

    TEST_F(UITextInputTest, ReleaseEndsTheFocusWithoutACallback) {
        _text.Focus(_name);
        _text.Release(_code);
        EXPECT_TRUE(_text.IsFocused(_name));

        _text.Release(_name);
        EXPECT_FALSE(_text.HasFocus());
        EXPECT_FALSE(_window->active);
        EXPECT_EQ(_name.losses, 0);
    }

    TEST_F(UITextInputTest, ALeftPressThatNobodyTakesIsAClickOutside) {
        _text.Focus(_name);
        EXPECT_FALSE(_input.DispatchMouseButtonDown(Press()));
        EXPECT_FALSE(_text.HasFocus());
        EXPECT_EQ(_name.losses, 1);
    }

    TEST_F(UITextInputTest, APressKeepsTheFocusOnlyWhenTheHolderClaimsItOrItIsNotTheLeftButton) {
        PressedPlace place;
        place.input = &_text;
        _input.Register(place, 0);
        _text.Focus(_name);

        _input.DispatchMouseButtonDown(Press(SDL_BUTTON_RIGHT));
        EXPECT_TRUE(_text.IsFocused(_name));

        place.claims = &_name;
        _input.DispatchMouseButtonDown(Press());
        EXPECT_TRUE(_text.IsFocused(_name));

        place.claims = &_code;  // a claim of a field that holds nothing keeps nobody
        _input.DispatchMouseButtonDown(Press());
        EXPECT_FALSE(_text.HasFocus());
        _input.Unregister(place);
    }

    TEST_F(UITextInputTest, APressThatFocusesAnotherFieldLeavesItFocused) {
        PressedPlace place;
        place.input = &_text;
        place.focuses = &_code;
        _input.Register(place, 0);
        _text.Focus(_name);

        _input.DispatchMouseButtonDown(Press());

        EXPECT_TRUE(_text.IsFocused(_code));
        EXPECT_EQ(_name.losses, 1);
        EXPECT_EQ(_code.losses, 0);
        _input.Unregister(place);
    }

    TEST_F(UITextInputTest, ACallbackMayDestroyItsOwnHandler) {
        auto doomed = MakeUnique<RecordingTextHandler>();
        doomed->onKey = [this, &doomed] {
            _text.Release(*doomed);
            doomed.reset();
        };
        _text.Focus(*doomed);

        EXPECT_TRUE(_text.DispatchKeyDown(SDLK_RETURN, SDL_KMOD_NONE, false));

        EXPECT_EQ(doomed, nullptr);
        EXPECT_FALSE(_text.HasFocus());
        EXPECT_FALSE(_window->active);
    }

    TEST_F(UITextInputTest, TheOldHolderMayDestroyTheNewOneAsItLosesTheFocus) {
        auto doomed = MakeUnique<RecordingTextHandler>();
        _name.onLost = [this, &doomed] {
            _text.Release(*doomed);
            doomed.reset();
        };
        _text.Focus(_name);

        _text.Focus(*doomed);

        EXPECT_FALSE(_text.HasFocus());
        EXPECT_FALSE(_window->active);
    }

    TEST_F(UITextInputTest, UpdateBlursAHolderThatNoLongerKeepsTheFocus) {
        _text.Focus(_name);
        _text.Update();
        EXPECT_TRUE(_text.HasFocus());

        _name.keeps = false;
        _text.Update();

        EXPECT_FALSE(_text.HasFocus());
        EXPECT_EQ(_name.losses, 1);
        EXPECT_FALSE(_window->active);
    }

    TEST_F(UITextInputTest, UpdateAsksTheWindowAgainOnlyWhenTheFieldMoved) {
        _text.Focus(_name);
        _text.Update();
        _text.Update();
        EXPECT_EQ(_window->starts.size(), 1u);

        _name.request.area.y += 40.0f;
        _text.Update();

        ASSERT_EQ(_window->starts.size(), 2u);
        EXPECT_FLOAT_EQ(_window->starts[1].area.y, 30.0f);
    }

    TEST_F(UITextInputTest, WithoutImGuiATextInputEndedFromOutsideIsThePersonsBlur) {
        _text.Focus(_name);
        _window->active = false;  // the keyboard of a phone was closed

        _text.Update();

        EXPECT_FALSE(_text.HasFocus());
        EXPECT_EQ(_name.losses, 1);
    }

    TEST_F(UITextInputTest, WithImGuiATextInputEndedFromOutsideIsStartedAgain) {
        ImGui::CreateContext();
        _text.Focus(_name);
        _window->active = false;  // ImGui's backend stopped it with its own text box

        _text.Update();

        EXPECT_TRUE(_text.IsFocused(_name));
        EXPECT_TRUE(_window->active);
        EXPECT_EQ(_window->starts.size(), 2u);
    }

    TEST_F(UITextInputTest, TheTextInputOfATypingImGuiBoxIsNotStopped) {
        ImGui::CreateContext();
        _text.Focus(_name);
        ImGui::GetIO().WantTextInput = true;

        _text.Blur();

        EXPECT_EQ(_window->stops, 0);
    }

    TEST_F(UITextInputTest, AWindowThatTakesNoTextDoesNotEndTheFocus) {
        CoreManager::GetMainWindowManager().SetMainWindow(New<PlainWindow>());
        _text.Focus(_name);

        _text.Update();

        EXPECT_TRUE(_text.IsFocused(_name));
    }

    TEST_F(UITextInputTest, APasteReachesTheHolderOnlyWhileItHoldsTheFocus) {
        ClipboardEvents::PasteEvent::Emit(StringView("before"));
        _text.Focus(_name);
        _text.Focus(_code);
        ClipboardEvents::PasteEvent::Emit(StringView("during"));
        _text.Blur();
        ClipboardEvents::PasteEvent::Emit(StringView("after"));

        EXPECT_TRUE(_name.texts.empty());
        EXPECT_EQ(_code.texts, (Vector<String>{"during"}));
    }

}  // namespace BECore::Tests
