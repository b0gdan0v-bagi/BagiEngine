#pragma once

#include <BECore/Scene/SceneControl.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ControlService;

    namespace ScriptStateErrors {
        /// The node's script has no running instance: not stepped yet, or it could not be started
        inline constexpr StringView kNotStarted = "script_not_started";
    }  // namespace ScriptStateErrors

    /**
     * @brief Registers `script_state`: what the running script of a node keeps in its `self`
     *
     * `{node, index?, script?, member?, value?, remove?}` over a ScriptComponent of the node of the active scene, only while the app plays
     * (`no_active_app` while the scenes are edited). Every access is raw: no metamethod and no function of the script runs.
     *
     * A node with several scripts takes `index` (from 0 among them) or `script` (the file, the first of two), not both; with neither the call is
     * `invalid_params` and the message lists the files in order. A node with one needs neither.
     *
     * - `{node}` to `{id, node, script, error?, state, truncated?}`: the members of `self` and the class defaults the instance has not
     *   written, functions left out. A node is `{"node": path}`, a component or object `{"object": type}`, a vector `{x, y, z}`, a table
     *   whose keys are 1..n an array; depth, entries and text are bounded.
     * - `{node, member}` to the same with `member` and `value` in place of `state`; @p member is a path as `bagi.get` takes it, a list
     *   counted from 1.
     * - `{node, member, value}` or `{node, member, remove: true}` writes `self` and answers what the member reads then, `created` when
     *   it read nothing before. A table that is a default of the class is copied into `self` first, so no other instance sees the write.
     *   `value: null` removes too. `{x, y, z}` over a vector stays a vector; a member that holds a node, object or function is
     *   `read_only`, as is a frozen table. A write is journaled, a read is not, and neither marks a scene unsaved.
     *
     * Errors besides those of a scene method's `node`: `component_not_found` (no script, none at `index`, none of the file `script`), `script_not_started`, `invalid_path`, `too_long`,
     * `not_found`, `not_a_value`, `read_only`, `type_mismatch`, `out_of_range`, `invalid_params`.
     */
    void RegisterScriptStateControl(ControlService& service, SceneProvider activeScene);

}  // namespace BECore
