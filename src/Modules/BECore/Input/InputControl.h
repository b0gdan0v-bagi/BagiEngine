#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class ControlCall;
    class ControlService;
    class IUIInputHandler;
    class UIInput;

    /// The pointer id of a click or a drag made over the control API (`click_at`, `ui_click`, `drag_at`): an id no real mouse has (SDL numbers mice from 1), so a handler that tells pointers apart
    /// sees one pointer of its own
    inline constexpr uint32_t kControlPointerId = 0;

    /// The word that the `takenBy` of every click by name (`ui_click`, `scene_click`) has for a press no handler took
    struct ClickNames {
        static constexpr auto takenByNone = "none"_intern;
    };

    /// What a click at a point came to
    struct PointClick {
        bool consumed = false;                   ///< a handler took the press
        const IUIInputHandler* taker = nullptr;  ///< who took it; to compare only, it may be gone after the click
    };

    /// Moves the pointer to the output pixel (@p x, @p y), presses @p button and releases it through @p input, as a person does
    PointClick ClickOutputPoint(UIInput& input, float x, float y, uint8_t button, uint32_t which);

    /**
     * @brief Fails @p call with `no_active_app` while the scenes are edited. @return whether it did
     *
     * A click then reaches no game, but a toggle or a slider under it would change authored content with no undo step. A pause is no editing.
     */
    [[nodiscard]] bool FailClickWhileEditing(ControlCall& call);

    /// The SDL button of the member `button` of a click: "left" (also when absent), "right" or "middle"; else its `invalid_params`
    [[nodiscard]] std::expected<uint8_t, ControlError> RequireParamButton(JsonView params);

    /// The pointer id of the member `which` of a click or a wheel, `kControlPointerId` when absent; else its `invalid_params`
    [[nodiscard]] std::expected<uint32_t, ControlError> RequireParamPointer(JsonView params);

    /// Turns the wheel by (@p dx, @p dy) with the pointer at the output pixel (@p x, @p y) through @p input; @p flipped is SDL's `SDL_MOUSEWHEEL_FLIPPED`. The pointer is not moved first:
    /// a wheel carries its own position, and a person's wheel does not move the pointer. @return whether a handler took it
    bool WheelOutputPoint(UIInput& input, float x, float y, float dx, float dy, bool flipped, uint32_t which);

    /**
     * @brief Registers the control API methods `click_at`, `drag_at` and `wheel_at`, which go through `UIInput` with no element name.
     *
     * The "output" space is render output pixels, the pixels of a `screenshot`; "scene" is scene units of the active scene, mapped by the transform
     * of its last draw (the 2D camera and then the fit), so `step` a frame first: `no_scene` when there is none. A number that is not finite, or
     * outside +-kMaxClickCoordinate, is `invalid_params`. Every param is checked before anything is pressed or sent.
     * `click_at` and `drag_at` also fail with `no_active_app` (`FailClickWhileEditing`). Each answer comes after its events.
     *
     * `consumed` says whether a handler took the press or the wheel: a scene target (`ClickableComponent`, a game's `PointerTargetComponent`),
     * a canvas, a scrollable document. What nobody takes reaches game code as the raw mouse events (`MouseWheelEvent` for a wheel).
     *
     * `drag_at` presses, makes equal moves with the button held and releases, all in one call and no frame between: a slider follows the moves,
     * a scene target gets its press, drags and release.
     *
     * Registering twice replaces the handler.
     */
    void RegisterInputControl(ControlService& service);

}  // namespace BECore
