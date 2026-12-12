#pragma once

namespace BECore {

    class ControlService;

    /**
     * @brief Registers `script_reload` (`{path?}` to `{scripts: [{path, swapped, error?}]}`): reads the scripts of every scene again
     *
     * A script is a file some ScriptComponent has started, or failed to start; with `path` only that one, else `unknown_script`.
     * `swapped` says the call replaced the code, which the components take up at their next update; `error` why the file cannot be used.
     */
    void RegisterScriptControl(ControlService& service);

}  // namespace BECore
