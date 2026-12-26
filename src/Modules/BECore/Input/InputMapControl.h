#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Utils/EnumUtils.h>
#include <SDL3/SDL_scancode.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class ControlCall;
    class ControlService;
    class InputMap;

    /// How a client presses a name: an axis takes a value, a mapped action is held or pressed, a name only a button sends can only be pressed
    CORE_ENUM(ControlNameKind, uint8_t, Axis, Action, Unbound)

    /// An action or axis a client names
    struct ControlNamedInput {
        PoolString name;
        ControlNameKind kind = ControlNameKind::Action;
    };

    /// The key a client names by its SDL scancode name; `invalid_params` when it names none
    [[nodiscard]] std::expected<SDL_Scancode, ControlError> FindControlKey(StringView text);

    /// The mapped action or axis, or the name of `ActionsLibrary`, that @p text is; `invalid_params` when it is neither, or a mouse axis, which no value holds. Interns nothing
    [[nodiscard]] std::expected<ControlNamedInput, ControlError> FindControlInput(const InputMap& map, StringView text);

    /// The answer of a press while the scenes are edited, when nothing may be pressed: true when @p call got it. A release is never refused
    [[nodiscard]] bool FailPressWhileEditing(ControlCall& call);

    /// A key goes down or up for the holder `InputSource::Control`, so the text focus, the map and `KeyDownEvent` see a real key
    void SetControlKey(InputMap& map, SDL_Scancode scancode, bool down);

    /// Holds @p input at @p value beside its bindings, 0 releases. An unbound action holds nothing: it is emitted once for any other value
    void HoldControlInput(InputMap& map, const ControlNamedInput& input, float value);

    /// Emits the action once and holds nothing
    void PressControlAction(InputMap& map, const ControlNamedInput& input);

    /**
     * @brief Registers the control API methods of the keys, the mouse axes and the action map: `key_down`, `key_up`, `input_action`, `mouse_move` and `input_state`, over @p map
     *
     * | Method | Params | Errors beside `invalid_params` |
     * |--------|--------|--------------------------------|
     * | key_down | {"key": SDL scancode name, as `InputActions` takes} | `no_active_app` while the scenes are edited |
     * | key_up | {"key"} | |
     * | input_action | an action: {"name", "state"?: "press" (default), "down" or "up"}; an axis: {"name", "value": -1 to 1, 0 releases} | `no_active_app` for a press while editing |
     * | mouse_move | at least one of {"dx"?, "dy"?: window units, +y down, "capture"?: boolean} | `no_active_app` for a movement or `capture` true while editing |
     * | input_state | {} | |
     *
     * All five answer `InputStateAnswer`: actions with `down`, axes with `value`, and the two cursor states of `CursorCapture`. `input_state` lists every mapped one; the others those the
     * call drives (for a key, what its bindings name; for `mouse_move`, the mouse axes) and those held or off 0 now, since the whole map after each press is mostly rows that say nothing.
     *
     * `mouse_move` feeds `InputMap::AddMouseMovement`, whether the cursor is captured or not: the mouse axes read it in the next game frame, so the answer still has their old values.
     * A mouse axis takes no value: `input_action` and `input_play` refuse its name.
     *
     * A key goes through `InputMap::DispatchKeyDown` / `Up` as the holder `InputSource::Control`, so the text focus, the map and `KeyDownEvent` see a real key; no text is typed and ImGui is
     * not involved. The "name" of `input_action` is a mapped action or axis, or a name of `ActionsLibrary`, which can only be pressed. No pause gates these methods, and what "down" or an
     * axis value holds stays until it is released or a Play stops. A refused call changes nothing.
     *
     * Registering twice replaces the handlers.
     */
    void RegisterInputMapControl(ControlService& service, InputMap& map);

}  // namespace BECore
