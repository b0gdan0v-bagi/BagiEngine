#include <BECore/Input/UITextInput.h>
#include <BECore/Types/Types.h>
#include <CoreSDL/SDLWebTextInput.h>
#include <SDL3/SDL_keycode.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class WrittenDown : public IUITextHandler {
        public:
            [[nodiscard]] bool KeepsTextFocus() const override {
                return true;
            }

            [[nodiscard]] TextInputRequest GetTextInputRequest() const override {
                return {};
            }

            void OnTextInput(StringView utf8) override {
                texts.emplace_back(utf8.data(), utf8.size());
            }

            void OnTextEditing(StringView composition) override {
                compositions.emplace_back(composition.data(), composition.size());
            }

            void OnTextKey(SDL_Keycode key, SDL_Keymod /*mod*/, bool /*repeat*/) override {
                keys.push_back(key);
            }

            void OnTextFocusLost() override {
                ++lost;
            }

            Vector<String> texts;
            Vector<String> compositions;
            Vector<SDL_Keycode> keys;
            int lost = 0;
        };

    }  // namespace

    namespace {

        /// Writes each call down as one word, so a test reads the order the router made them in
        class RecordingSink final : public IWebTextSink {
        public:
            [[nodiscard]] bool HasFocus() const override {
                return true;
            }

            void Text(StringView utf8) override {
                calls.push_back("text:" + String(utf8.data(), utf8.size()));
            }

            void Composition(StringView composition) override {
                calls.push_back("composition:" + String(composition.data(), composition.size()));
            }

            void Backspace() override {
                calls.emplace_back("backspace");
            }

            void Enter() override {
                calls.emplace_back("enter");
            }

            void Closed() override {
                calls.emplace_back("closed");
            }

            Vector<String> calls;
        };

    }  // namespace

    TEST(SDLWebTextInputSinkTest, EveryCodeReachesTheSinkInItsOwnCall) {
        RecordingSink sink;
        RouteWebTextEvent(sink, kWebTextCodeText, "a", true);
        RouteWebTextEvent(sink, kWebTextCodeComposition, "ни", true);
        RouteWebTextEvent(sink, kWebTextCodeBackspace, {}, true);
        RouteWebTextEvent(sink, kWebTextCodeEnter, {}, true);
        RouteWebTextEvent(sink, kWebTextCodeClosed, {}, true);
        RouteWebTextEvent(sink, -1, "x", true);

        EXPECT_EQ(sink.calls, (Vector<String>{"text:a", "composition:ни", "backspace", "enter", "closed"}));
    }

    TEST(SDLWebTextInputSinkTest, ASinkGetsNoKeyboardInputWhenItDoesNotReachTheGameButStillTheClose) {
        RecordingSink sink;
        RouteWebTextEvent(sink, kWebTextCodeText, "a", false);
        RouteWebTextEvent(sink, kWebTextCodeBackspace, {}, false);
        RouteWebTextEvent(sink, kWebTextCodeClosed, {}, false);

        EXPECT_EQ(sink.calls, (Vector<String>{"closed"}));
    }

    class SDLWebTextInputTest : public ::testing::Test {
    protected:
        void SetUp() override {
            input.Focus(field);
        }

        void TearDown() override {
            input.Release(field);
        }

        void Route(int code, StringView text = {}, bool keyboardReachesGame = true) {
            RouteWebTextEvent(input, code, text, keyboardReachesGame);
        }

        UITextInput input;
        WrittenDown field;
    };

    TEST_F(SDLWebTextInputTest, EachEventOfThePageReachesTheFieldOnce) {
        Route(kWebTextCodeText, "a");
        Route(kWebTextCodeComposition, "ни");
        Route(kWebTextCodeComposition, "");
        Route(kWebTextCodeText, "ни");
        Route(kWebTextCodeBackspace);
        Route(kWebTextCodeEnter);

        EXPECT_EQ(field.texts, (Vector<String>{"a", "ни"}));
        EXPECT_EQ(field.compositions, (Vector<String>{"ни", ""}));
        EXPECT_EQ(field.keys, (Vector<SDL_Keycode>{SDLK_BACKSPACE, SDLK_RETURN}));
        EXPECT_TRUE(input.IsFocused(field));
    }

    TEST_F(SDLWebTextInputTest, WhileTheKeyboardDoesNotReachTheGameNothingIsTyped) {
        Route(kWebTextCodeText, "a", false);
        Route(kWebTextCodeComposition, "b", false);
        Route(kWebTextCodeBackspace, {}, false);
        Route(kWebTextCodeEnter, {}, false);

        EXPECT_TRUE(field.texts.empty());
        EXPECT_TRUE(field.compositions.empty());
        EXPECT_TRUE(field.keys.empty());
        EXPECT_TRUE(input.IsFocused(field));
    }

    TEST_F(SDLWebTextInputTest, AClosedKeyboardTakesTheFocusEvenThen) {
        Route(kWebTextCodeClosed, {}, false);

        EXPECT_FALSE(input.HasFocus());
        EXPECT_EQ(field.lost, 1);
    }

    TEST_F(SDLWebTextInputTest, AnUnknownCodeChangesNothing) {
        Route(-1, "a");
        Route(kWebTextCodeClosed + 1, "a");

        EXPECT_TRUE(field.texts.empty());
        EXPECT_TRUE(field.keys.empty());
        EXPECT_TRUE(input.IsFocused(field));
    }

}  // namespace BECore::Tests
