#pragma once

#include <BECore/MainWindow/TextInputRequest.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class UITextInput;

    /// The integers the JavaScript of the hidden input writes for what happened on it (`RouteWebTextEvent`); only Text and Composition carry a text
    inline constexpr int kWebTextCodeText = 0;
    inline constexpr int kWebTextCodeComposition = 1;
    inline constexpr int kWebTextCodeBackspace = 2;
    inline constexpr int kWebTextCodeEnter = 3;
    inline constexpr int kWebTextCodeClosed = 4;  ///< the input lost the browser's focus though the game did not take it: the keyboard was closed

    /// Where the events of the page's hidden input end up: a text field of the game (UITextInput) or of ImGui. Main thread.
    class IWebTextSink {
    public:
        virtual ~IWebTextSink() = default;

        /// A field of this sink holds the text focus; the poll takes nothing from the page while it is false
        [[nodiscard]] virtual bool HasFocus() const = 0;

        virtual void Text(StringView utf8) = 0;
        virtual void Composition(StringView composition) = 0;
        virtual void Backspace() = 0;
        virtual void Enter() = 0;

        /// The keyboard is closed: the field has nothing to type into any more
        virtual void Closed() = 0;
    };

    /**
     * @brief Gives one event of the page's hidden input to the focused text field of @p sink.
     *
     * Text and keys are keyboard input and are dropped when @p keyboardReachesGame is false. A closed keyboard takes the text focus
     * either way: a field that kept it would have no keyboard to be typed into. A code that is none of the above changes nothing.
     * Pure, so it runs, and is tested, on every platform.
     */
    void RouteWebTextEvent(IWebTextSink& sink, int code, StringView text, bool keyboardReachesGame);

    /// The same for the focused field of the game's @p input
    void RouteWebTextEvent(UITextInput& input, int code, StringView text, bool keyboardReachesGame);

#ifdef __EMSCRIPTEN__
    /**
     * @brief Opens the browser's keyboard for a field of a touch page: places a hidden input over @p request's area and focuses it.
     *
     * Does nothing on a page whose pointer is fine (a mouse): SDL's own key events type there. Calling it again moves the input.
     */
    void StartWebTextInput(const TextInputRequest& request);

    /// Blurs the hidden input and forgets what it queued
    void StopWebTextInput();

    /// The bottom of the canvas the page's keyboard covers (`KeyboardInsetUnits` over the canvas' rectangle and `window.visualViewport`), in window units for a window
    /// @p windowWidthUnits wide; 0 where the page has no visual viewport
    [[nodiscard]] float WebKeyboardInsetUnits(float windowWidthUnits);

    /**
     * @brief Routes what the hidden input queued since the last frame; costs nothing while @p sink has no field focused.
     * @return true when there was something, which is input of the person
     */
    bool PollWebTextInput(IWebTextSink& sink, bool keyboardReachesGame);

    /// The same for the focused field of the game's @p input
    bool PollWebTextInput(UITextInput& input, bool keyboardReachesGame);
#endif

}  // namespace BECore
