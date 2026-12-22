# LuauHost: hot reload and profiling

The rest of the module is in `../../CLAUDE.md`, whose section names the text below refers to.

## Hot reload

The file of a script is watched while a component that started it, or failed to, holds it (`FileWatcher`, so not on the web nor where watching is off). `script_reload` (`{path?}`) reads the files again in every build: it answers `{scripts: [{path, swapped, error?}]}`. A file a `ScriptComponent` of a loaded scene names but no class holds yet (nothing runs while a scene is edited) gets a row too, with the syntax or read error `content_validate` gives and `swapped` false; the file is read once per path, never at attach. `unknown_script` is a path no component names. A read acts only on a changed text.

- The new chunk is compiled and run first. When that fails, or the file is gone, the old code keeps running, `error` of each instance says why and the log gets one line; the running text coming back clears it.
- New code replaces each instance at its next update (a paused or edited scene takes it when it plays): `save()` of the old one when the new class has `restore`, its `stop()`, then a new instance with `start()` and `restore(state)`. Without both methods, or when `save` gives `nil`, it restarts. Subscriptions are the new instance's own.
- An instance that an error stopped is replaced too, and one whose load failed starts: its `save` is tried, its `stop` is not called. A failing `save` or `restore` is an error of the instance, and the old code is still replaced.

**On a web page** nothing watches files. `script_reload` (over the control link, so a web Debug build) or, in the editor page, a Stop and a new Play read them again, from the page's own file system. The browser's console gets each line of an error's stack trace as an error of its own, so a smoke that expects one allows them all.

## Profiling

`ScriptProfiler` says what of the scripts is hot, over every VM of the process. Off at start; `script_profile` switches it on, in every build, `ENGINE_PROFILER` or not.

- **Hooks:** each `start`, `update`, `fixedUpdate`, `stop`, `save`, `restore` and event handler is counted per script file (a handler's row is named after the event's type): calls, total, longest. A time holds all the call did, a hook it caused included.
- **Functions:** no sampling thread (the web has none). The VM's interrupt, always installed for the budgets, at each safepoint (call, return, loop back edge) charges the time since the last one to the script function on top, so a function's time is its own and an engine call it made is part of it. Engine time between hooks is charged to nothing.
- **Zones:** with `BE_PROFILER` each call of a hook is a zone `assets/scripts/x.luau:update`, whether `script_profile` is on or not (`Profiler/CLAUDE.md`).
- **Cost:** off, a hook and a safepoint each pay a check of the flag. On, every safepoint reads the clock and looks the function up, which inflates tight loops: compare the times with each other, not with a run that had profiling off.
