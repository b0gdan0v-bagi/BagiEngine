#pragma once

namespace BECore {

    class ControlService;
    class FileSystem;

    /**
     * @brief Registers the control methods of the script files, of the script guide and of the script log
     *
     * A script path is a virtual path under `assets/` that ends in `.luau`; `script_read` and `script_write` refuse any other with `invalid_params`.
     *
     * - `script_list` to `{scripts: [path]}`: every script file of the `assets` mount, sorted, a file of several layers once.
     * - `script_read {path}` to `{path, text}`; `unknown_script` when there is no file to read.
     * - `script_write {path, text, old?}` to `{path, file, created, swapped, error?, warnings?}`: writes the file to disk, making its folders, where a write
     *   of the content goes (FileSystem::WriteTarget), then reads it again as `script_reload` does. A file exists when it lies in a layer of
     *   `assets`: one that FileSystem::ResolvePath finds elsewhere is left alone, and the write makes the file in the top layer. `file` is the real
     *   path, `error` why the text does not compile or cannot replace the running code: the file is written all the same. A text over the size
     *   limit is `invalid_params`, a failed write `write_failed`. A refused call writes nothing. `warnings` is that of the file's `script_reload` row.
     *   With `old`, `text` replaces that piece of an existing file: `invalid_params` when there is no file or `old` is not in it exactly once (the
     *   message says how often). A file no node names has the declaration problems alone.
     * - `script_reload {path?}` to `{scripts: [{path, swapped, error?, warnings?}]}`: reads the scripts of every scene again. A script here is a file some
     *   ScriptComponent has started, or failed to start, or that any ScriptComponent of a node of a loaded scene names while none has run yet (not played):
     *   its row has the syntax or read error `content_validate` gives and `swapped` false. With `path` only that one, else `unknown_script`.
     *   `swapped` says the call replaced the code, which the components take up at their next update; `error` why the file cannot be used.
     *   `warnings` has a line for each declaration of the file that is not understood (ScriptDeclarationSet::problems), then one with the scene,
     *   the node and the field for every value a ScriptComponent of the script stores in a loaded scene and the declarations leave unused
     *   (ScriptFieldValues::ForEachUnused), up to a bound and then their count; absent when there is none, and from a row with `error`.
     * - `script_guide {type?}` to `{text}`: what a script sees of this program's API (ScriptGuide.h); the index when `type` is absent or empty,
     *   else the annotation of that type and of its ancestors. `unknown_type` for a type there is not, `invalid_params` for a `type` that is no string.
     * - `script_profile {enable?, reset?, limit?}` to `{enabled, functions: [{path, name, line, selfMs, samples}], hooks: [{path, hook, calls, totalMs,
     *   maxMs}]}` (ScriptProfiler): `enable` switches profiling and it stays so; both lists sorted by time, hottest first, at most `limit` rows
     *   each; with `reset` the record is dropped after the answer. A function's time is its own, a hook's holds everything its call did.
     * - `script_log {mark?}` to `{lines: [{sequence, level, message}], next, dropped, truncated?}`: the lines of ScriptLog from `mark` on. `next`
     *   is the mark of the next call, `dropped` how many lines since the mark are no longer kept. Without `mark` it holds the newest
     *   ControlLog::kMaxLogSinceLines lines at most, and `truncated` is true when older kept ones were left out; with one, `0` too, the whole span.
     *
     * It also names this module's log category to the service, so that a script error or warning stands in the answer of the call that moved the app
     * (BECore/Control/ControlScriptErrors.h).
     *
     * `script_state`, what a running script keeps in its `self`, is ScriptState.h's; the overload over the engine's file system registers it too.
     *
     * @p files is what the list, a read and a write work on; a reload reads through the engine's own file system, so another one is for a test.
     */
    void RegisterScriptControl(ControlService& service, FileSystem& files);

    /// Over the engine's file system
    void RegisterScriptControl(ControlService& service);

}  // namespace BECore
