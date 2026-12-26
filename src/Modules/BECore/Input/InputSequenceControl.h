#pragma once

#include <cstddef>
#include <cstdint>

namespace BECore {

    class ControlService;
    class InputMap;

    /// Most steps of one `input_play`
    inline constexpr size_t kMaxInputSequenceSteps = 256;

    /// Most frames of one `input_play`: a client waits a limited time for an answer, so what one `step` call should take
    inline constexpr uint32_t kMaxInputSequenceFrames = 1800;

    /**
     * @brief Registers `input_play`, which plays keys, actions and frames over @p map in one call
     *
     * | Params | Answer | Errors beside `invalid_params` |
     * |--------|--------|--------------------------------|
     * | {"steps": [{"key"?, "name"?, "value"?, "hold"?, "wait"?, "times"?}], "dt"?} | `InputPlayAnswer` | `no_active_app` while the scenes are edited |
     *
     * A step holds one key (`key`, as `key_down`) or one action or axis (`name` with `value` for an axis, as `input_action`), or nothing, for `hold` frames (1 or more,
     * default 1), releases it and runs `wait` frames (default 1), `times` times (default 1). 1 to kMaxInputSequenceSteps steps and kMaxInputSequenceFrames frames in
     * all; `dt` as in `step`. A name only a button sends is pressed once at the start of its step.
     *
     * Every step is checked before anything is pressed. The answer comes after the last frame. A script error that is logged during the call, or the end of the Play,
     * stops it: `done` false and `stoppedAt`, the index of the step (the errors themselves: ControlScriptErrors.h). Each key and name a step plays is released on
     * every way out, a shutdown too, even one a client held before.
     *
     * Registering twice replaces the handler.
     */
    void RegisterInputSequenceControl(ControlService& service, InputMap& map);

}  // namespace BECore
