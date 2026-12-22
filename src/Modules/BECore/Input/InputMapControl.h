#pragma once

namespace BECore {

    class ControlService;
    class InputMap;

    /**
     * @brief Registers the control API methods of the keys and the action map: `key_down`, `key_up`, `input_action` and `input_state`, over @p map
     *
     * | Method | Params | Errors beside `invalid_params` |
     * |--------|--------|--------------------------------|
     * | key_down | {"key": SDL scancode name, as `InputActions` takes} | `no_active_app` while the scenes are edited |
     * | key_up | {"key"} | |
     * | input_action | an action: {"name", "state"?: "press" (default), "down" or "up"}; an axis: {"name", "value": -1 to 1, 0 releases} | `no_active_app` for a press while the scenes are
     * edited |
     * | input_state | {} | |
     *
     * All four answer `InputStateAnswer`: every mapped action with `down`, every mapped axis with `value`.
     *
     * A key goes through `InputMap::DispatchKeyDown` / `Up` as the holder `InputSource::Control`, so the text focus, the map and `KeyDownEvent` see a real key; no text is typed and ImGui is
     * not involved. The "name" of `input_action` is a mapped action or axis, or a name of `ActionsLibrary`, which can only be pressed. No pause gates these methods, and what "down" or an
     * axis value holds stays until it is released or a Play stops. A refused call changes nothing.
     *
     * Registering twice replaces the handlers.
     */
    void RegisterInputMapControl(ControlService& service, InputMap& map);

}  // namespace BECore
