#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <cstdint>

namespace BECore {

    class InputMap;
    class UIInput;

    /// What a press in the editor viewport is for, "Clicks: App / Editor" to a person: Play hands it to the game as the window would, Edit keeps it for the editor
    CORE_ENUM(ViewportInputMode, uint8_t, Play, Edit)

    /// Where one press goes
    CORE_ENUM(ViewportInputTarget, uint8_t, Game, Editor)

    /// Where the press of a button went, kept from the press to its release (None: not held)
    CORE_ENUM(ViewportPressTarget, uint8_t, None, Game, Editor)

    /// What the pointer is: a touch or a pen reaches the game with the `which` of the real window, so a game's touch regime sees it
    CORE_ENUM(ViewportPointerSource, uint8_t, Mouse, Touch, Pen)

    /// The input mode in effect: @p chosen while a game runs, and Edit while the scenes are edited, when no game takes a press
    [[nodiscard]] ViewportInputMode EffectiveInputMode(ViewportInputMode chosen, bool editingScenes);

    /// @return where a press goes: the mode's target, or the other one while the one-off modifier is held
    [[nodiscard]] ViewportInputTarget ResolveTarget(ViewportInputMode mode, bool oneOffModifier);

    /// A drag on empty space shorter than this (screen units, in x and in y) is a plain click, not a rubber band
    inline constexpr float kBoxSelectMinDrag = 4.0f;

    /// True when the pointer moved from (@p startX, @p startY) to (@p nowX, @p nowY) far enough, in x or in y, for a box selection
    [[nodiscard]] bool IsBoxSelectDrag(float startX, float startY, float nowX, float nowY, float threshold = kBoxSelectMinDrag);

    /// Holds a drag back until the pointer has left the press by kBoxSelectMinDrag, so that a press that did not move changes nothing; from then on the drag follows the pointer,
    /// back over the press too. Screen units
    class ViewportDragLatch {
    public:
        void Press(Vec2 at) {
            _start = at;
            _open = false;
        }

        /// The pointer is at @p now; true once it has moved far enough since the press
        bool Follow(Vec2 now) {
            _open = _open || IsBoxSelectDrag(_start.x, _start.y, now.x, now.y);
            return _open;
        }

        [[nodiscard]] bool IsOpen() const {
            return _open;
        }

    private:
        Vec2 _start;
        bool _open = false;
    };

    /// The bits of the `modifiers` field of the viewport events (kSelectionModifierCtrl, kSelectionModifierShift of SceneSelection.h) for the keys held
    [[nodiscard]] uint32_t SelectionModifiersOf(bool ctrl, bool shift);

    /// The mouse buttons the viewport follows, by the ImGui index: 0 left, 1 right, 2 middle
    inline constexpr int kViewportButtonCount = 3;

    /// The pointer of one frame, already in the units of the scene: the position, the delta and the wheel are in target pixels
    /// (the image's top-left corner is (0, 0)), so the widget divides its screen units by the zoom before it fills this
    struct ViewportPointerFrame {
        float x = 0.0f;
        float y = 0.0f;
        float deltaX = 0.0f;
        float deltaY = 0.0f;
        float moveX = 0.0f;  // the same delta in window units, which the zoom does not change: what a mouse axis reads
        float moveY = 0.0f;
        bool hovered = false;  // the pointer is over the image's hit area
        bool down[kViewportButtonCount] = {};
        bool clicked[kViewportButtonCount] = {};    // pressed in this frame
        bool released[kViewportButtonCount] = {};   // released in this frame
        uint8_t clicks[kViewportButtonCount] = {};  // the click count of a press (1 single, 2 double)
        uint32_t modifiers = 0;                     // the selection keys held (SelectionModifiersOf), carried by an edit click
        float wheelX = 0.0f;
        float wheelY = 0.0f;
        ViewportPointerSource source = ViewportPointerSource::Mouse;
    };

    /// A finger's left press in the Editor target is no edit click until it is known to be a tap, which is at its release: the frames of the press carry neither
    /// click nor release, and the frame of the @p tap carries both (the position is the release's). Other buttons are left as they are.
    void HoldBackTouchClick(ViewportPointerFrame& frame, bool tap);

    /**
     * @brief Turns the pointer of the viewport image into the game's input, or into an edit click.
     *
     * No ImGui and no renderer: the widget fills a ViewportPointerFrame and calls Forward() once per frame. The events the game
     * gets are the ones the real window gives (UIInput::Dispatch*, so a canvas sees them before game code does), with `which` of a touch
     * or a pen kept.
     *
     * The target of a press is decided at the press and kept to its release, so a press and its release always go the same way,
     * even when the mode flips or the modifier is let go in between. In the Editor target the game gets no press, no motion and no
     * wheel, and the press goes to the sink as an edit click.
     *
     * A motion `UIInput` did not consume, from a mouse or a pen, also feeds the mouse axes of `InputMap` while no cursor capture is requested.
     */
    class ViewportPointer {
    public:
        using EditClickSink = MoveOnlyFunction<void(const ViewportEditClickEvent&)>;

        /// A frame: motion while the pointer is over the image or a game press is held, the presses and the releases of the buttons, the wheel
        void Forward(const ViewportPointerFrame& frame, ViewportInputMode mode, bool oneOffModifier, UIInput& uiInput, const EditClickSink& editClickSink);

        /// Lets go of every held press (the game no longer gets the mouse): a game press is released at a point off the output, so the holder of
        /// its capture, the app and `InputMap` hear of it and nothing is clicked
        void Release(UIInput& uiInput);

        /// For a captured cursor, which points at nothing: Release(), and the element under the forwarded mouse or pen is left
        void PointAtNothing(UIInput& uiInput);

        /// Forgets every held press for a Stop, which releases `InputMap` itself and replaces what holds a capture: no event follows
        void Reset();

        /// Forgets every held press for a widget that dies, which runs no handler of the scene: `InputMap` alone is told its buttons are up
        void Abandon(InputMap& inputMap);

        /// A press that began in the game and is not released yet
        [[nodiscard]] bool IsGameHeld() const;

    private:
        ViewportPressTarget _held[kViewportButtonCount] = {};
        uint32_t _which[kViewportButtonCount] = {};  // of a game press: the `which` its capture and its held button are kept under
        uint32_t _hovering = 0;                      // the `which` of the last motion of a mouse or a pen the game got
    };

}  // namespace BECore
