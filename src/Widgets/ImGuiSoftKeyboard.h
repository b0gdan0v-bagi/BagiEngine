#pragma once

#include <BECore/MainWindow/TextInputRequest.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

struct ImGuiPlatformImeData;

namespace BECore {

    /// How much of the field's window a person keeps clear of the field's edge when it is scrolled into view, in ems (the font size): the caret is not glued to the keyboard
    inline constexpr float kKeyboardScrollMarginEm = 1.0f;

    /// The width of the area a field asks the platform for: the caret, as the SDL backend asks too (the platform reads the place of the line and not its length)
    inline constexpr float kImeCaretWidthUnits = 1.0f;

    /// What the window's text input is asked to do about the ImGui field that is typing
    CORE_ENUM(SoftKeyboardAction, uint8_t, None, Start, Move, Stop)

    /**
     * @brief The request an ImGui text field makes of the platform: the field's line at `InputPos` of @p data, a plain-text keyboard.
     *
     * @param origin the place of the viewport that holds the field in ImGui's screen units: with the multi-viewport ImGui's coordinates are the desktop's,
     * and the window's units start at its own corner. The area is in window units, as IMainWindow::StartTextInput takes it.
     */
    [[nodiscard]] TextInputRequest TextInputRequestOf(const ImGuiPlatformImeData& data, Vec2 origin);

    /**
     * @brief What to do with the window's text input when ImGui reports its IME data again.
     *
     * @param previousWantsText a field was typing at the report before
     * @param wantsText a field is typing now
     * @param gameFieldHasFocus a field of the game holds the text focus (UITextInput): it owns the keyboard, so ImGui's field letting go must not stop it
     * @param requestChanged the request differs from the one given last
     */
    [[nodiscard]] SoftKeyboardAction DecideTextInput(bool previousWantsText, bool wantsText, bool gameFieldHasFocus, bool requestChanged);

    /**
     * @brief The bottom of the window that an on-screen keyboard of a browser covers, in window units.
     *
     * The page tells the canvas' rectangle and the visible part of the page in CSS pixels: the canvas is as wide as the window, so the scale to window
     * units is the ratio of the widths. Never negative; 0 for a canvas or a window with no width and for non-finite input.
     *
     * @param canvasBottomCss the bottom edge of the canvas in the page's viewport
     * @param visibleBottomCss the bottom edge of the part of the page the keyboard leaves (`visualViewport.offsetTop + height`)
     */
    [[nodiscard]] float KeyboardInsetUnits(float canvasBottomCss, float visibleBottomCss, float canvasWidthCss, float windowWidthUnits);

    /**
     * @brief How far to scroll a window's content down (negative: up) so that a field lies inside it with @p margin to spare.
     *
     * 0 when it is inside already; a field taller than the room gets its top edge in view.
     */
    [[nodiscard]] float ScrollToKeepVisible(float fieldTop, float fieldBottom, float windowTop, float windowBottom, float margin);

}  // namespace BECore
