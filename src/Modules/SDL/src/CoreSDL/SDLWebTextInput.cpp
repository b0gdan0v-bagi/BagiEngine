#include "SDLWebTextInput.h"

#include <BECore/Input/UITextInput.h>
#include <BECore/MainWindow/KeyboardInset.h>
#include <SDL3/SDL_keycode.h>

#ifdef __EMSCRIPTEN__
#include <BECore/Time/FrameWake.h>
#include <emscripten/em_asm.h>
#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>

// The JavaScript of EM_ASM calls these runtime functions; EM_ASM code does not pull them in by itself
EM_JS_DEPS(bagi_text_input, "$lengthBytesUTF8,$stringToUTF8");

// A listener of the page cannot be an SDL event, so it ends the loop's rest itself
extern "C" EMSCRIPTEN_KEEPALIVE void BagiWebTextInputWake() {
    BECore::WakeMainLoop();
}
#endif

namespace BECore {

    namespace {

        class UITextInputSink final : public IWebTextSink {
        public:
            explicit UITextInputSink(UITextInput& input) : _input(input) {}

            [[nodiscard]] bool HasFocus() const override {
                return _input.HasFocus();
            }

            void Text(StringView utf8) override {
                _input.DispatchText(utf8);
            }

            void Composition(StringView composition) override {
                _input.DispatchTextEditing(composition);
            }

            void Backspace() override {
                _input.DispatchKeyDown(SDLK_BACKSPACE, SDL_KMOD_NONE, false);
            }

            void Enter() override {
                _input.DispatchKeyDown(SDLK_RETURN, SDL_KMOD_NONE, false);
            }

            void Closed() override {
                _input.Blur();
            }

        private:
            UITextInput& _input;
        };

    }  // namespace

    void RouteWebTextEvent(IWebTextSink& sink, int code, StringView text, bool keyboardReachesGame) {
        if (code == kWebTextCodeClosed) {
            sink.Closed();
            return;
        }
        if (!keyboardReachesGame) {
            return;
        }
        switch (code) {
            case kWebTextCodeText:
                sink.Text(text);
                break;
            case kWebTextCodeComposition:
                sink.Composition(text);
                break;
            case kWebTextCodeBackspace:
                sink.Backspace();
                break;
            case kWebTextCodeEnter:
                sink.Enter();
                break;
            default:
                break;
        }
    }

    void RouteWebTextEvent(UITextInput& input, int code, StringView text, bool keyboardReachesGame) {
        UITextInputSink sink(input);
        RouteWebTextEvent(sink, code, text, keyboardReachesGame);
    }

#ifdef __EMSCRIPTEN__
    namespace {

        constexpr int kNoWebTextEvent = -1;

        // The JavaScript of EM_ASM is stringized as it stands: keep it between clang-format off/on and put no comma outside parentheses
        // The state of the page lives in window.bagiTextInput, made at the first focus on a touch page:
        //   input       the hidden input; its value is one space, so that a Backspace always has something to delete
        //   active      the game holds the text focus there; nothing is queued otherwise
        //   composing   an input method composes: the deletions then are its own
        //   queue       what happened, in order, taken one by one by TakePageTextEvent
        //   outgoing    the text being copied to the C++ side
        // clang-format off
        void ShowPageInput(const Rect& area, bool digitsOnly) {
            EM_ASM({
                if (!window.matchMedia || !window.matchMedia("(pointer: coarse)").matches) {
                    return;
                }
                var s = window.bagiTextInput;
                if (!s) {
                    s = {};
                    window.bagiTextInput = s;
                    s.codeText = $5;
                    s.codeComposition = $6;
                    s.codeBackspace = $7;
                    s.codeEnter = $8;
                    s.codeClosed = $9;
                    s.active = false;
                    s.composing = false;
                    s.queue = [];
                    s.outgoing = "";

                    var input = document.createElement("input");
                    s.input = input;
                    input.id = "bagi-text-input";
                    input.type = "text";
                    input.setAttribute("autocomplete", "off");
                    input.setAttribute("autocorrect", "off");
                    input.setAttribute("autocapitalize", "off");
                    input.setAttribute("spellcheck", "false");
                    input.setAttribute("aria-hidden", "true");
                    // Not seen and not touched (the canvas below gets the taps); a smaller font makes iOS zoom the page at the focus
                    input.style.cssText = "position:fixed;opacity:0;pointer-events:none;border:0;padding:0;margin:0;outline:none;"
                        + "background:transparent;color:transparent;caret-color:transparent;font-size:16px;";

                    s.push = function(code, text) {
                        if (!s.active) {
                            return;
                        }
                        var entry = {};
                        entry.code = code;
                        entry.text = text;
                        s.queue.push(entry);
                        _BagiWebTextInputWake();
                    };
                    s.reset = function() {
                        input.value = " ";
                        input.setSelectionRange(1, 1);
                    };

                    // What the input types itself must not reach SDL's handlers of the window, which would type it a second time or
                    // keep the browser from editing. Other keys and chords (a hardware keyboard) go on to SDL
                    input.addEventListener("keydown", function(e) {
                        var chord = (e.ctrlKey || e.metaKey) && !e.altKey;
                        var composes = e.isComposing || e.keyCode === 229;
                        var types = e.key.length === 1 || e.key === "Backspace" || e.key === "Enter" || e.key === "Unidentified";
                        if (composes || (!chord && types)) {
                            e.stopPropagation();
                        }
                        if (e.key === "Enter" && !chord && !composes) {
                            e.preventDefault();
                            s.push(s.codeEnter, "");
                        }
                    });
                    input.addEventListener("keypress", function(e) {
                        e.stopPropagation();
                    });
                    input.addEventListener("beforeinput", function(e) {
                        var type = e.inputType;
                        if (type === "insertText" && e.data) {
                            s.push(s.codeText, e.data);
                        } else if (type.indexOf("delete") === 0 && type.indexOf("Backward") > 0 && !s.composing) {
                            s.push(s.codeBackspace, "");
                        }
                        // A composition cannot be stopped and ends in compositionend; a paste arrives through the clipboard
                        if (type.indexOf("Composition") < 0) {
                            e.preventDefault();
                        }
                    });
                    input.addEventListener("input", function() {
                        if (!s.composing) {
                            s.reset();
                        }
                    });
                    input.addEventListener("compositionstart", function() {
                        s.composing = true;
                    });
                    input.addEventListener("compositionupdate", function(e) {
                        s.push(s.codeComposition, e.data || "");
                    });
                    input.addEventListener("compositionend", function(e) {
                        s.composing = false;
                        s.push(s.codeComposition, "");
                        if (e.data) {
                            s.push(s.codeText, e.data);
                        }
                        s.reset();
                    });
                    input.addEventListener("blur", function() {
                        s.composing = false;
                        s.push(s.codeClosed, "");
                    });
                    document.body.appendChild(input);
                }

                var el = s.input;
                var canvas = Module["canvas"];
                var origin = canvas.getBoundingClientRect();
                el.style.left = (origin.left + $0) + "px";
                el.style.top = (origin.top + $1) + "px";
                el.style.width = Math.max($2, 1) + "px";
                el.style.height = Math.max($3, 1) + "px";

                var mode = $4 ? "numeric" : "text";
                if (el.getAttribute("inputmode") !== mode) {
                    // A keyboard takes its kind when it opens
                    if (document.activeElement === el) {
                        s.active = false;
                        el.blur();
                    }
                    el.setAttribute("inputmode", mode);
                }
                s.active = true;
                if (document.activeElement !== el) {
                    s.composing = false;
                    s.reset();
                    el.focus({ preventScroll: true });
                }
            }, area.x, area.y, area.w, area.h, digitsOnly ? 1 : 0, kWebTextCodeText, kWebTextCodeComposition, kWebTextCodeBackspace, kWebTextCodeEnter, kWebTextCodeClosed);
        }

        void HidePageInput() {
            EM_ASM({
                var s = window.bagiTextInput;
                if (!s) {
                    return;
                }
                s.active = false;
                s.queue.length = 0;
                s.input.blur();
            });
        }

        // Moves the oldest queued event to `outgoing`; its code, or kNoWebTextEvent
        int TakePageTextEvent() {
            return EM_ASM_INT({
                var s = window.bagiTextInput;
                if (!s || s.queue.length === 0) {
                    return $0;
                }
                var entry = s.queue.shift();
                s.outgoing = entry.text;
                return entry.code;
            }, kNoWebTextEvent);
        }

        // Copies `outgoing` into @p out in two steps: the size, then the bytes into a buffer sized here
        void CopyPageText(String& out) {
            out.clear();
            const int bytes = EM_ASM_INT({ return lengthBytesUTF8(window.bagiTextInput.outgoing); });
            if (bytes > 0) {
                out.resize(static_cast<size_t>(bytes) + 1);  // stringToUTF8 counts the terminator in its limit
                EM_ASM({ stringToUTF8(window.bagiTextInput.outgoing, $0, $1); }, out.data(), bytes + 1);
                out.resize(static_cast<size_t>(bytes));
            }
        }

        // The page's measures in CSS pixels: the canvas' bottom and width, and the bottom of what the keyboard leaves of the page; the visible bottom is the
        // canvas' own where the browser has no visualViewport, which makes an inset of 0
        void ReadPageMeasures(double (&measures)[3]) {
            EM_ASM({
                var canvas = Module["canvas"];
                var rect = canvas.getBoundingClientRect();
                var viewport = window.visualViewport;
                var visibleBottom = viewport ? viewport.offsetTop + viewport.height : rect.bottom;
                HEAPF64[$0 >> 3] = rect.bottom;
                HEAPF64[($0 >> 3) + 1] = visibleBottom;
                HEAPF64[($0 >> 3) + 2] = rect.width;
            }, measures);
        }
        // clang-format on

    }  // namespace

    void StartWebTextInput(const TextInputRequest& request) {
        ShowPageInput(request.area, request.digitsOnly);
    }

    void StopWebTextInput() {
        HidePageInput();
    }

    float WebKeyboardInsetUnits(float windowWidthUnits) {
        double measures[3] = {};
        ReadPageMeasures(measures);
        return KeyboardInsetUnits(static_cast<float>(measures[0]), static_cast<float>(measures[1]), static_cast<float>(measures[2]), windowWidthUnits);
    }

    bool PollWebTextInput(IWebTextSink& sink, bool keyboardReachesGame) {
        if (!sink.HasFocus()) {
            return false;
        }
        bool any = false;
        String text;
        for (int code = TakePageTextEvent(); code != kNoWebTextEvent; code = TakePageTextEvent()) {
            any = true;
            CopyPageText(text);
            RouteWebTextEvent(sink, code, StringView(text.data(), text.size()), keyboardReachesGame);
        }
        return any;
    }

    bool PollWebTextInput(UITextInput& input, bool keyboardReachesGame) {
        UITextInputSink sink(input);
        return PollWebTextInput(sink, keyboardReachesGame);
    }
#endif

}  // namespace BECore
