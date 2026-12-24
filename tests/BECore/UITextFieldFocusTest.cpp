#include <BECore/Clipboard/FakeClipboard.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Common/Printers.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <Events/ClipboardEvents.h>
#include <SDL3/SDL_keyboard.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Hud holds a field `Name`, a digits field `Code`, a field inside `Group` (an element that can be disabled) and empty space on the right. Side is a second canvas,
        // scaled to twice its units; Top is a modal canvas over everything, hidden at the start
        constexpr const char* kFocusXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Name" x="20" y="20" width="216" height="48" fontSize="20">
            <components><component type="UIInputClicker"/><component type="UITextFieldComponent" bind="name" action="Submit"/></components>
          </element>
          <element type="UIElement" name="Code" x="20" y="100" width="216" height="48" fontSize="20">
            <components><component type="UIInputClicker"/><component type="UITextFieldComponent" bind="code" action="Join" filter="Digits"/></components>
          </element>
          <element type="UIElement" name="Group" x="20" y="180" width="216" height="48">
            <components><component type="UIInputClicker" stateLook="false"/></components>
            <children>
              <element type="UIElement" name="Inner" width="216" height="48" fontSize="20">
                <components><component type="UITextFieldComponent" bind="inner"/></components>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
    <node name="Side" layer="11"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Note" x="400" y="20" width="216" height="48" fontSize="20">
            <components><component type="UITextFieldComponent" bind="note"/></components>
          </element>
        </elements>
      </component>
    </components></node>
    <node name="Top" layer="20"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize" modal="true" visible="false">
        <elements/>
      </component>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes/></scene>
</scenes></SceneManager>)";

        constexpr float kEmptyX = 700.0f;
        constexpr float kEmptyY = 500.0f;
        constexpr float kFarRight = 200.0f;  // from the left edge of a field: past the end of any short value
        constexpr float kLeftEdge = 1.0f;

        /// A window that keeps what it was asked of its text input
        class AskedWindow : public IMainWindow {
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
            void StartTextInput(const TextInputRequest& request) override {
                last = request;
                active = true;
            }
            void StopTextInput() override {
                active = false;
            }
            [[nodiscard]] bool IsTextInputActive() const override {
                return active;
            }

            TextInputRequest last;
            bool active = false;
        };

        /// Runs a function on every action, as a game's handler would
        class ActionHandler : public SubscriptionHolder {
        public:
            explicit ActionHandler(MoveOnlyFunction<void()> run) : _run(std::move(run)) {
                Subscribe<InputEvents::ActionEvent, &ActionHandler::OnAction>(this);
            }

        private:
            void OnAction(const InputEvents::ActionEvent& /*event*/) {
                _run();
            }

            MoveOnlyFunction<void()> _run;
        };

    }  // namespace

    class UITextFieldFocusTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            _window = New<AskedWindow>();
            CoreManager::GetMainWindowManager().SetMainWindow(_window);
            ASSERT_NO_FATAL_FAILURE(LoadScene(kFocusXml));
            UseCanvas("Hud"_intern);
            Draw();
        }

        void TearDown() override {
            SDL_SetModState(SDL_KMOD_NONE);
            Text().Blur();
            UISceneFixture::TearDown();
            CoreManager::GetMainWindowManager().SetMainWindow(IntrusivePtr<IMainWindow>());
        }

        static UITextInput& Text() {
            return CoreManager::GetUIInput().GetTextInput();
        }

        static StringView Var(const char* name) {
            return CoreManager::GetUIVars().Get(PoolString::Intern(name));
        }

        /// An element of any canvas of the scene
        UIElement& Of(const char* canvas, const char* name) {
            UseCanvas(PoolString::Intern(canvas));
            return El(name);
        }

        UITextFieldComponent& Field(const char* name = "Name") const {
            return ComponentOf<UITextFieldComponent>(name);
        }

        /// A point @p fromLeft units into the element, at half its height
        static bool Press(const UIElement& element, float fromLeft) {
            return CoreManager::GetUIInput().DispatchMouseButtonDown(Button(element.rect.x + fromLeft, element.rect.y + element.rect.h * 0.5f, true));
        }

        static bool Release(const UIElement& element, float fromLeft) {
            return CoreManager::GetUIInput().DispatchMouseButtonUp(Button(element.rect.x + fromLeft, element.rect.y + element.rect.h * 0.5f, false));
        }

        static void Click(const UIElement& element, float fromLeft = kFarRight) {
            Press(element, fromLeft);
            Release(element, fromLeft);
        }

        static void ClickEmptySpace() {
            CoreManager::GetUIInput().DispatchMouseButtonDown(Button(kEmptyX, kEmptyY, true));
            CoreManager::GetUIInput().DispatchMouseButtonUp(Button(kEmptyX, kEmptyY, false));
        }

        static void Key(SDL_Keycode key, SDL_Keymod mod = SDL_KMOD_NONE) {
            EXPECT_TRUE(Text().DispatchKeyDown(key, mod, false));
        }

        /// The caret of `Name` after a click that focuses it @p fromLeft units into it
        size_t CaretAfterClickAt(float fromLeft) {
            Click(El("Name"), fromLeft);
            const size_t caret = Field().GetEdit().GetCaret();
            Text().Blur();
            return caret;
        }

        /// `Name` focused, then what @p lose does, then a frame: the focus must be gone and the field no longer edited
        void ExpectLost(const char* name, FunctionRef<void()> lose) {
            UseCanvas("Hud"_intern);
            UITextFieldComponent& field = Field(name);
            Click(El(name));
            ASSERT_TRUE(field.IsEdited()) << name;
            lose();
            Text().Update();
            if (Text().HasFocus()) {
                Draw();
                Text().Update();
            }
            EXPECT_FALSE(Text().HasFocus());
            EXPECT_FALSE(field.IsEdited());
        }

        IntrusivePtr<AskedWindow> _window;
        ActionLog _actions;
    };

    TEST_F(UITextFieldFocusTest, AClickFocusesAFieldOnTheReleaseWithTheCaretUnderThePointer) {
        CoreManager::GetUIVars().Set("name"_intern, "abcdefgh");
        Draw();
        UIElement& name = El("Name");
        EXPECT_TRUE(Press(name, kLeftEdge));
        EXPECT_FALSE(Text().HasFocus()) << "a press alone is no click";
        Release(name, kFarRight);
        ASSERT_TRUE(Text().HasFocus());
        EXPECT_EQ(_canvas->GetTextFocus(), &name);
        EXPECT_TRUE(Field().IsEdited());
        EXPECT_EQ(Field().GetEdit().GetCaret(), 8u);
        Text().Blur();

        EXPECT_EQ(CaretAfterClickAt(kLeftEdge), 0u);
        const size_t middle = CaretAfterClickAt(40.0f);
        EXPECT_GT(middle, 0u);
        EXPECT_LT(middle, 8u);
    }

    TEST_F(UITextFieldFocusTest, ADragOverTheFocusedFieldSelectsAndAShiftPressExtends) {
        CoreManager::GetUIVars().Set("name"_intern, "abc");
        Draw();
        UIElement& name = El("Name");
        Click(name, kFarRight);

        Press(name, kLeftEdge);
        EXPECT_TRUE(Text().HasFocus()) << "a press on the focused field is its own";
        EXPECT_FALSE(Field().GetEdit().HasSelection());
        CoreManager::GetUIInput().DispatchMouseMotion(Motion(kEmptyX, kEmptyY, SDL_BUTTON_LMASK));
        EXPECT_EQ(Field().GetEdit().GetSelectedText(), StringView("abc")) << "the drag follows the pointer out of the field";
        Release(name, kFarRight);
        EXPECT_TRUE(Text().HasFocus());
        EXPECT_EQ(Field().GetEdit().GetSelectedText(), StringView("abc"));

        Click(name, kLeftEdge);
        EXPECT_FALSE(Field().GetEdit().HasSelection());
        SDL_SetModState(SDL_KMOD_LSHIFT);
        Click(name, kFarRight);
        EXPECT_EQ(Field().GetEdit().GetSelectedText(), StringView("abc"));
    }

    TEST_F(UITextFieldFocusTest, TypedTextAndPastesGoIntoTheVariableOfTheFocusedField) {
        Click(El("Code"));
        EXPECT_TRUE(Text().DispatchText("4"));
        EXPECT_TRUE(Text().DispatchText("x"));
        ClipboardEvents::PasteEvent::Emit(StringView("2\n7"));
        EXPECT_EQ(Var("code"), StringView("427"));
        EXPECT_EQ(Var("name"), StringView(""));
        EXPECT_EQ(_actions.Total(), 0u);
    }

    TEST_F(UITextFieldFocusTest, TheEditingKeysEditTheFocusedField) {
        const auto clipboard = New<FakeClipboard>();
        const ScopedClipboardBackend backend(clipboard);
        CoreManager::GetUIVars().Set("name"_intern, "abcde");
        Draw();
        Click(El("Name"));

        Key(SDLK_BACKSPACE);
        EXPECT_EQ(Var("name"), StringView("abcd"));
        Key(SDLK_HOME);
        Key(SDLK_DELETE);
        EXPECT_EQ(Var("name"), StringView("bcd"));
        Key(SDLK_RIGHT);
        Key(SDLK_RIGHT, SDL_KMOD_LSHIFT);
        EXPECT_EQ(Field().GetEdit().GetSelectedText(), StringView("c"));
        Key(SDLK_C, SDL_KMOD_LGUI);
        EXPECT_EQ(clipboard->Content(), "c");
        Key(SDLK_END);
        Key(SDLK_LEFT);
        EXPECT_EQ(Field().GetEdit().GetCaret(), 2u);
        Key(SDLK_A, SDL_KMOD_LCTRL | SDL_KMOD_LALT);
        EXPECT_FALSE(Field().GetEdit().HasSelection()) << "AltGr types, it is no shortcut";
        Key(SDLK_A, SDL_KMOD_LCTRL);
        Key(SDLK_X, SDL_KMOD_LCTRL);
        EXPECT_EQ(clipboard->Content(), "bcd");
        EXPECT_EQ(Var("name"), StringView(""));
        Key(SDLK_F5);
        EXPECT_TRUE(Text().HasFocus()) << "a key the field does not use is still taken from the game";
    }

    TEST_F(UITextFieldFocusTest, EnterGivesTheFocusUpAndEmitsTheActionOnceWithNoValue) {
        for (const SDL_Keycode enter : {SDLK_RETURN, SDLK_KP_ENTER}) {
            _actions.Clear();
            Click(El("Name"));
            Text().DispatchText("a");
            Key(enter);
            EXPECT_FALSE(Text().HasFocus());
            EXPECT_FALSE(Field().IsEdited());
            EXPECT_FALSE(Text().DispatchKeyDown(enter, SDL_KMOD_NONE, true)) << "the repeat is the game's";
            ASSERT_EQ(_actions.Total(), 1u);
            EXPECT_EQ(_actions.LastAction(), "Submit"_intern);
            EXPECT_TRUE(_actions.LastValue().Empty());
            EXPECT_EQ(_actions.LastNode(), _canvas->GetNode().GetNodeId());
        }
    }

    TEST_F(UITextFieldFocusTest, EscapeAndAClickOutsideKeepTheTextAndEmitNothing) {
        Click(El("Name"));
        Text().DispatchText("ab");
        Key(SDLK_ESCAPE);
        EXPECT_FALSE(Text().HasFocus());

        Click(El("Name"));
        Text().DispatchText("c");
        ClickEmptySpace();
        EXPECT_FALSE(Text().HasFocus());
        EXPECT_FALSE(Field().IsEdited());
        EXPECT_EQ(Var("name"), StringView("abc"));
        EXPECT_EQ(_actions.Total(), 0u);
    }

    TEST_F(UITextFieldFocusTest, WhileAnInputMethodComposesEnterAndEscapeAreItsOwn) {
        Click(El("Name"));
        Text().DispatchTextEditing("ni");
        Key(SDLK_RETURN);
        Key(SDLK_ESCAPE);
        EXPECT_TRUE(Text().HasFocus());
        EXPECT_EQ(_actions.Total(), 0u);
        Text().DispatchText("n");
        Key(SDLK_RETURN);
        EXPECT_EQ(_actions.Count("Submit"), 1u);
    }

    TEST_F(UITextFieldFocusTest, APressOnAnotherFieldMovesTheFocus) {
        Click(El("Name"));
        Click(El("Code"));
        EXPECT_EQ(_canvas->GetTextFocus(), &El("Code"));
        EXPECT_FALSE(Field("Name").IsEdited());
        EXPECT_TRUE(Field("Code").IsEdited());
        Text().DispatchText("5");
        EXPECT_EQ(Var("code"), StringView("5"));
        EXPECT_EQ(Var("name"), StringView(""));
        EXPECT_EQ(_actions.Total(), 0u);
    }

    TEST_F(UITextFieldFocusTest, TwoCanvasesShareOneFocus) {
        UIElement& name = Of("Hud", "Name");
        UIElement& note = Of("Side", "Note");
        Click(name);
        Click(note);
        EXPECT_EQ(Canvas("Hud"_intern)->GetTextFocus(), nullptr);
        EXPECT_EQ(Canvas("Side"_intern)->GetTextFocus(), &note);
        EXPECT_FALSE(name.GetComponent<UITextFieldComponent>()->IsEdited());
        Text().DispatchText("hi");
        EXPECT_EQ(Var("note"), StringView("hi"));

        Click(name);
        EXPECT_EQ(Canvas("Side"_intern)->GetTextFocus(), nullptr);
        EXPECT_FALSE(note.GetComponent<UITextFieldComponent>()->IsEdited());
    }

    TEST_F(UITextFieldFocusTest, AModalCanvasAboveTakesThePressSoTheFieldLosesTheFocusAndGetsNone) {
        UIElement& name = El("Name");
        Click(name);
        Canvas("Top"_intern)->_visible = true;
        Draw();
        Click(name);
        EXPECT_FALSE(Text().HasFocus());
        EXPECT_FALSE(Field().IsEdited());
    }

    TEST_F(UITextFieldFocusTest, ACanvasThatCanTakeNoInputLosesTheFocus) {
        ExpectLost("Name", [&] { _canvas->_visible = false; });
        _canvas->_visible = true;
        Draw();
        ExpectLost("Name", [&] { _canvas->_inputEnabled = false; });
        _canvas->_inputEnabled = true;
        ExpectLost("Name", [&] { _manager->SetActiveScene("Other"_intern); });
        Draw();

        Click(El("Name"));
        _canvas->SetEnabled(false);
        EXPECT_FALSE(Text().HasFocus()) << "at once";
    }

    TEST_F(UITextFieldFocusTest, AFieldThatIsHiddenDisabledOrGoneLosesTheFocus) {
        ExpectLost("Name", [&] { _canvas->SetElementVisible("Name"_intern, false); });
        _canvas->SetElementVisible("Name"_intern, true);
        Draw();
        ExpectLost("Inner", [&] { _canvas->SetElementVisible("Group"_intern, false); });
        _canvas->SetElementVisible("Group"_intern, true);
        Draw();
        ExpectLost("Name", [&] { ComponentOf<UIInputClicker>("Name").disabled = true; });
        ComponentOf<UIInputClicker>("Name").disabled = false;
        ExpectLost("Inner", [&] { ComponentOf<UIInputClicker>("Group").disabled = true; });
        ComponentOf<UIInputClicker>("Group").disabled = false;

        const IntrusivePtr<UIElement> inner(&El("Inner"));
        ExpectLost("Inner", [&] {
            El("Group").children.clear();
            _canvas->Invalidate();
        });
    }

    TEST_F(UITextFieldFocusTest, ADisabledFieldIsNotFocusedByAClick) {
        ComponentOf<UIInputClicker>("Group").disabled = true;
        Click(El("Inner"));
        EXPECT_FALSE(Text().HasFocus());
    }

    TEST_F(UITextFieldFocusTest, TextThatArrivesBeforeTheNextFrameDoesNotReachAHiddenField) {
        Click(El("Name"));
        _canvas->_visible = false;
        Text().DispatchText("late");
        EXPECT_EQ(Var("name"), StringView(""));
        EXPECT_FALSE(Text().HasFocus());
    }

    TEST_F(UITextFieldFocusTest, ASubmitHandlerMayDestroyTheScene) {
        const ActionHandler closer([&] {
            _canvas.Reset();
            _manager.Reset();
        });

        Click(El("Name"));
        Key(SDLK_RETURN);
        EXPECT_FALSE(_manager);
        EXPECT_FALSE(Text().HasFocus());
    }

    TEST_F(UITextFieldFocusTest, ACanvasDestroyedWithTheFocusReleasesIt) {
        Click(El("Name"));
        _canvas.Reset();
        _manager.Reset();
        EXPECT_FALSE(Text().HasFocus());
        EXPECT_FALSE(_window->active);
    }

    TEST_F(UITextFieldFocusTest, TheWindowIsToldWhereTheFocusedFieldIsAndThatItTakesDigits) {
        const UIElement& code = El("Code");
        Click(code);
        EXPECT_TRUE(_window->active);
        EXPECT_TRUE(_window->last.digitsOnly);
        ExpectRect(_window->last.area, code.rect);

        const UIElement& name = El("Name");
        Click(name);
        Text().Update();
        EXPECT_FALSE(_window->last.digitsOnly);
        ExpectRect(_window->last.area, name.rect);
    }

}  // namespace BECore::Tests
