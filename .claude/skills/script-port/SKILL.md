---
name: script-port
description: Moves a mechanic that a prototype wrote as a Luau script (a ScriptComponent) to a C++ component and proves both behave the same - picks what to port from the script profile, maps the script to a component, holds the two equal with bagi_equivalence.py on one scenario, then switches the content over; also carries a prototype made on a web editor page into an app repository of its own. Use when the user asks to port or rewrite a script in C++, says a prototype took off and scripts are slow or in the way, asks to make a web prototype into a real app, says "script-port", "перенеси скрипт в C++", "перепиши механику на C++", "прототип взлетел", "сделай из веб-прототипа игру".
---

# script-port

`/script-port <what to port>`. You rewrite one script as one component and show that nothing a player or a test can read has changed. `<engine>` is `.` in the engine repository and `engine` in an app; the tools are `<engine>/tools/control/` (`CLAUDE.md` there: scenario files, "Equivalence of two versions", the MCP server). The worked example is `tools/demo/`: `assets/scripts/demo_gem.luau`, `DemoGemHopComponent`, `tests/equivalence/` and ctest `BagiDemoEquivalence.gem`.

## 0. Where the prototype lives

In a checkout: go to step 1. On a web editor page, C++ work starts in a repository:

1. On the page, File > Export Changes downloads a zip (`<engine>/tools/webedit/CLAUDE.md`).
2. Make the app repository by `<engine>/NEW_APP.md`: its script writes a running app with a scene of its own.
3. `python3 engine/tools/webedit/apply_edits.py <zip> --as-app Bagi<Name> --dry-run`, then without `--dry-run`. The page's commit is unknown in the new repository, so a file that exists and differs is a conflict and nothing is written: delete the template's copy of a file the zip brings (`config/SceneConfig.xml` above all), and the template's test of that scene.
4. The zip holds only what the page saved. What the content names and the page did not save (sprites, node files, textures, components of the page's app) comes from that app's folder (`engine/tools/demo/` for BagiDemo), or the content stops naming it. Build and play it on scripts first.

## 1. Pick

Port one script file at a time, and only what is hot or has settled: a port gives up the reload of a running script.

Hot: `launch_app`, `script_profile(enable=True, reset=True)`, the calls of a scripted scenario (a mechanic at rest costs nothing and says nothing), `script_profile()`. `hooks` says which file and hook the time is in, `functions` where inside (`<engine>/src/Modules/LuauHost/CLAUDE.md`, "Profiling"). The times are inflated, so compare them with each other. A script that is not hot and still changes stays a script.

## 2. Map

Read the script whole and `<engine>/src/Modules/BECore/Scene/CLAUDE.md`, "Component lifecycle". The component goes where the app keeps its components, reflected (`BE_CLASS`), so run `cmake --preset` again.

| Script | C++ |
|--------|-----|
| the class's default fields | `BE_REFLECT_FIELD` with the same defaults; what an instance writes to `self` at run time is a plain member, reset in `OnAttached()` |
| `start()` | at the first `SceneFixedUpdateEvent` or `SceneUpdateEvent` the component gets, behind a flag; never in `OnAttached()`, which also runs while editing |
| `fixedUpdate(dt)`, `update(dt)` | `SubscribeInScene` of those events in `OnAttached()`: a disabled component and an inactive scene are skipped, as for a script |
| `stop()` | `OnDetached()`, only once started; it must not edit the tree |
| `self:component("T")` | `GetNode().GetComponent<T>()` |
| `self:find("A/B", "T")` | `FindSceneNodeByPath(GetScene().GetRootNode(), "A/B")` (`BECore/Scene/SceneNodePath.h`), then `GetComponent<T>()` |
| `self:on("XEvent", f)` | `SubscribeInScene<XEvent, &C::OnX>`; the handler also runs while the app is paused, and returns until the component started |
| `self:on(object, "member", f)` | the object's event member through a `SubscriptionHolder` (`Events/CLAUDE.md`), subscribed at start |
| `bagi.root("app")` | the active app object: your `IApp` class through its own accessor |
| `save()`, `restore(state)` | nothing: they serve the reload of a file |
| a write of a component's field | its setter, or the field and then `OnPropertyWritten("name")`: a script write calls it, a C++ write does not |
| `print` | `LOG_INFO` |
| `bagi.store.get` / `set` / `clear` | `CoreManager::GetScriptStore()`: `Get` (null when absent: apply the default), `Set`, `Remove` (a script's `set(name, nil)`), `Clear` (`BECore/Save/ScriptStore.h`); it is the script's own store, so the values it kept stay |

Traps:

- A script computes in doubles and many fields are floats: convert where the script stores, not earlier.
- `math.random` has no C++ twin: make the randomness an input (a seed or a field, `BECore/Random/`) or keep what depends on it out of the compared reads.
- Update lists run last registered first, so a swapped component updates at another point of the frame: a difference of one frame in what another component reads comes from that.
- C++ is under the rule of no allocations in a steady frame, and the engine's own names and types (`CLAUDE.md`, "Code style").

## 3. Write the scenario first, on the script

Before any C++. A scenario file (by hand, or `launch_app(record=...)`) that drives the mechanic through each of its branches and reads after each step what it changes (`scene_get`, `get_state`, a `screenshot` when the look is the point). Start the header with `--headless` and `--manual-clock`. Give the reads expectations (`pointers`) of what the script does and run it with `bagi_play.py`: a scenario in which nothing moves would call any two versions equal.

## 4. Port and compare

Keep the script and the content as they are. The second side gets the component by one of:

- **a setup file** (`--b-setup`): `scene_remove_component` of `ScriptComponent` (on a node with several, with the `index` of the ported one), `scene_add_component` of the new type, `scene_set` for values the node needs, for every node that runs the script (`tools/demo/tests/equivalence/gem_cpp_setup.jsonl`);
- **a content overlay** (`--b-flag=--content-overlay=<dir>`) with a changed copy of the content, for a node the scene methods cannot reach (a generated one) or content already switched over.

```bash
python3 <engine>/tools/control/bagi_equivalence.py build/<preset>/bin/<App> <scenario.jsonl> --b-setup <setup.jsonl>
```

It exits 0 when every call answered the same. A difference names the line, the pointer and both values: fix the component, not the scenario, and do not widen `--tolerance` or add `--ignore` without saying why. Then **break the port once** (change a number of the component), see the run fail, and put it back. While both versions live, register the comparison as a ctest (`BagiDemoEquivalence.gem` in `tools/demo/CMakeLists.txt`; an app names the tool through `${BAGI_ENGINE_DIR}`).

## 5. Switch over

1. Change the content through the control API (skill `content-edit`): remove the `ScriptComponent` (by `index` where the node has several), add the component, set its values.
2. Delete the script when no content names it, and the setup file and the equivalence test with it.
3. Keep the scenario: it goes to the app's scenario folder (`be_add_app_scenario_tests`), where its expectations hold the C++ version to what the script did. Run it.

BagiDemo keeps both versions on purpose, as the example.

## Never

Delete the script before the comparison passed and was seen to fail; port by guesswork without a scenario; change what the mechanic does in the same step (a change of behaviour is its own change, after the port).
