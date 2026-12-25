---
paths:
  - "tools/qa/**/*"
  - "tools/shots/**/*"
  - ".claude/skills/qa/**/*"
  - ".claude/skills/qa-loop/**/*"
---

# QA facts of this repository

Read by the skills `qa` (`.claude/skills/qa/SKILL.md`) and `qa-loop` (`.claude/skills/qa-loop/SKILL.md`; the library they drive: `tools/qa/CLAUDE.md`) and by `tools/shots/shots.py` (the `## Replay of a reproduction (the todo agents)

The commands the `todo-*` agents mean by "the replay commands of `qa-project.md`" for a `bug-*` entry: before the fix `python3 <engine>/tools/control/bagi_play.py <exe> <scenario>` fails, after it passes; when the repro plan says `bagi_play` passes, `python3 <engine>/tools/qa/bagi_qa.py replay --exe <exe> --invariants <invariants> <scenario>` finds the finding before (exit 1) and exits 0 after. An uncut recording is cut first with `bagi_qa.py shrink`, or the report says why it cannot be. The ctests are `<Exe>Scenario.<short>` and `<Exe>QaReplay.<short>` when the product registers them.

## Screenshots` set below). An app that carries this repository as the submodule `engine/` has a file of the same name with the same headings and fields: this file is its template. An app without the file is not tested by `/qa`. The build facts are in `build-project.md`, the todo areas in `todo-project.md`, not here.

## Terms

| Term | Meaning |
|------|---------|
| `<engine>` | `.` in the engine repository, `engine` in an app: the folder with `tools/qa/`. The same term as in `build-project.md`. |
| `<R>` | the repository whose product is tested: the one the session runs in. |
| `<product>` | the executable of `<R>`, from the field `Product` (the file is `build/<preset>/bin/<name>[.exe]`). |
| `<invariants>` | the app's invariants module, from the field `Invariants module`. |
| `<out>` | the folder of one session: `Out folder` + `<date>-<slug>/`. |

## Session

Fields the `qa` and `qa-loop` skills read. An app fills every row.

| Field | Meaning | Engine value |
|-------|---------|--------------|
| Product | the executable, built through the `build` skill if `build/<preset>/bin/` has none | `BagiStress` |
| Preset | the preset of the session, as the `build` skill picks it (`cmake --list-presets=build`) | the Debug preset of this OS (`macos-debug`) |
| Invariants module | the Python file of `tools/qa/CLAUDE.md` ("An app's invariants module"), relative to `<R>` | `tools/stress/qa/invariants.py` |
| Loop preset | what the unattended `/qa-loop` builds when the app is too slow in Debug for a long walk | the Debug `Preset` (`monkey_moves` keeps the slow scenes out) |
| Extra start flags | what `launch(extra=...)` adds to `--headless --manual-clock` | none |
| First scene | where the app is after `launch` | `sprites` with the default count (`get_state` says it) |
| Known state | how a session gets back to a start (`QaSession.reset(**params)`, the app's `reset`; in an editor after `play`) | `reset(scene=..., count=...)`: both optional, the rest (the language) goes to its defaults; `scene` is one of `get_state`'s `scenes` |
| Out folder | where sessions write; outside every repository (`QaSession` refuses a git work tree) | `~/.claude/plans/qa/` |
| Bug area | the area `todo add --area` takes; in an app its own area, or `engine` when the cause is in the engine (the skill decides by where the cause is) | `engine` |
| Bug id prefix | the id of an entry is `bug-<short>`, as the drafts name it | `bug-` |
| Scenario folder | the product's recorded scenarios, relative to `<R>`: the fix of a `bug-*` entry leaves its reproduction here as `<short>.jsonl`, and the ctests of `be_add_app_scenario_tests` glob it | `tools/stress/tests/scenarios/` |
| Editor content files | the tracked files an editor run must never change: the guard's second line (`QaSession` backs them up and puts them back, a restore is a finding; `tools/qa/CLAUDE.md`, "The session") and the "before" of the compare with the overlay's saved copy; `none` for an app with no editor charter | the member `EDITOR_CONTENT_FILES` of `<invariants>`: `tools/stress/config/SceneConfig.xml` |
| Editor charter | the command `/qa-loop` runs once per run, after the monkey sweeps; its exit codes are the sweep's (0 clean, 1 a bug, 2 a bad option, 77 skipped); `none` for an app with no editor charter | `python3 tools/stress/qa/editor_charter.py --exe <exe> --out <out> --charter all` |

**A browser app** is a product too: `tools/web/web_app.py` as the executable (`--exe`, `launch(exe=...)`), `BAGI_WEB_DIST` naming a packaged `web-debug` page. No `set_window`, recording of the app, profiler dump, editor flags or desktop reference pictures there (`.claude/rules/control-web-link.md`, "A browser app as an executable").

## Invariants

The generic ones (no new Warning / Error / Fatal line, every shown `ui_tree` canvas laid out, no canvas with `issues`, a version that never goes back, a listed action that is accepted) hold for every app and are in `tools/qa/CLAUDE.md`. The app's are in `<invariants>`; this section says them in words, the module is the truth.

Engine, `BagiStress` (the rules of `tools/stress/CLAUDE.md`, "Control API"):

- `scene` is one of `scenes`, `count` is an integer in `0..maxCount`, `language` is `en` or `ru`.
- The state version moves exactly when the state changes: an action that changes nothing leaves it, one that changes something moves it.
- An accepted `set_scene`, `set_count` or `set_language` shows what was asked, in its outcome and in the next `get_state`.
- A refused action (`invalid_params`, `illegal_action`) changes nothing.

## Standing charters

A charter is one sentence; the skill takes the first one when the user names none. The line after it is what the session has to cover.

| Charter | Covers |
|---------|--------|
| Every scene and every language switch | `set_scene` to each scene and `set_language` both ways in every scene, a few frames after each, a screenshot of each scene in both languages, the `ui_tree` check on the `ui` scene; the one error each of `cube`, `cubes`, `crowd` and `vegetation` logs headless (no 3D there) is not a finding |
| A count sweep up to the maximum | `set_count` through small counts and the listed half and double up to 100000, the sweep's own maximum, in each scene (never `maxCount` itself: a scene of that many nodes takes gigabytes); a refused `0` and `maxCount + 1`; at a large count the `ui` scene needs tens of seconds in a Debug build, so take it one scene at a time and keep the session to a few hundred calls |
| Reset and the manual clock | `reset` with and without `scene` / `count` from every scene, `step` with several `frames` and `dt`, the state the same after a `reset` as after a start, no frame advancing between two calls that do not `step` |
| RmlUi scene: documents, reload and wheel | only in a build with `ENGINE_UI_RMLUI` (`macos-rmlui-debug`, where `get_state.scenes` lists `rmlui`); `reset` to `rmlui` at a small and at a large count (a few hundred documents), `set_count` up and down, `set_language` both ways, `call_method` `ReloadRmlUiDocuments`, `wheel_at` over the panel (`x` 1700, `y` 920) on both axes and with both `flipped`, a `step` of a few dozen frames after each wheel, screenshots, the counters `Stress rmlui ...` of `frame_stats`. The scene makes many contexts and documents; it does not make hundreds of textures (the glyph pages are shared by all contexts), so it does not exercise the growth of the Vulkan descriptor pool |
| The editor: edit, save and reload a scene | `editor_charter.py --charter edit`: in a headless editor (`--editor`, no window) select the node `Run` of `StressEntities`, set a number, the layer and the name in the inspector, see the unsaved-changes marker, Save, see it go; the saved `SceneConfig.xml` differs from the one before in those edits only (the findings `editor.*`); a second start on the saved file shows the renamed node |
| The editor: panels and chords, no save | `editor_charter.py --charter panels`: open every panel this module knows from the menu of its category, close and open the App panel by its chord, open the command palette, filter it, close it, show the `ui` scene (a `play`, a `reset`, a `stop`), open and close each pinned panel by its tab of the rail (`editor.rail_panel_missing`, `editor.rail_panel_left`) and reset to the start layout with "Reset to Defaults" (`editor.reset_panel_left`), then open and pin a panel from "All" (`editor.all_panel_missing`, `editor.pin_missing`), send it to each place by its header buttons (`editor.panel_place_wrong`) and reset again (`editor.reset_place_left`); a picture of each; the content file is never written (`editor.content_file_written`) and the log stays clean |

## Monkey

`tools/qa/bagi_monkey.py` (`tools/qa/CLAUDE.md`, "The monkey") walks the app at random from a seed and stops at the first bug. What it reads from the app: `list_actions` and `ui_tree` for the generic moves, `list_methods` (the `window` moves only when `set_window` is listed, `click` only with `ui_click`, `reset` only with `reset`) and the optional `monkey_moves(answer, moves)` of `<invariants>`, which drops what is too slow and adds the app's own moves. The charter text of a run is the one of the table; `--start` and `--kinds` are its columns.

| Charter | Start | Kinds |
|---------|-------|-------|
| Every scene and every language switch | `{"scene": "sprites", "count": 20}` | all |
| A count sweep up to the maximum | not a monkey charter: a walk cannot keep a big count and a Debug `ui` scene at it in a minute, so `monkey_moves` caps `set_count` | none |
| Reset and the manual clock | `{"count": 20}` | `action,reset,step` |
| RmlUi scene: documents, reload and wheel | not a monkey charter: the monkey reaches the scene through the first charter's scene list (`reset` adds `rmlui` to it in that build) and finds its moves there | none |
| The editor: edit, save and reload a scene | not a monkey charter: the walk knows `list_actions` and `ui_tree`, not ImGui; `/qa-loop` runs the field `Editor charter` once per run | none |
| The editor: panels and chords, no save | not a monkey charter, as above | none |

Budget per seed: the runner's default steps and 3 minutes (`--minutes 3`), whichever ends first. Engine, `BagiStress`: `monkey_moves` drops a `set_count` above `MONKEY_MAX_COUNT` and every move to the scenes `cube`, `cubes`, `crowd` and `vegetation` (headless they log an error by design), and adds a `reset` to each other scene of `state.scenes` with a small count; on the scene `rmlui` it also adds a `wheel_at` over the panel (both axes, `flipped`) and the `call_method` `ReloadRmlUiDocuments`, as kind `click` (the runner follows a `click` with a `step`). The cap needs no lower value for that scene (measured in `invariants.py`). An app's file has the same headings: its charters, start parameters and kinds, and what its `monkey_moves` does.

## Known deviations

What is not a bug. The module's `KNOWN_DEVIATIONS` holds the names; the reason for each is written here, never a name without one.

Engine, `BagiStress`: none today. These are not names but properties the editor charters meet, so they are no findings:

- The `ui` scene in the editor: its `Screen` canvas takes the shape of the viewport panel (not the stress grid's view size), while the stress grid fills a view of its own size, so its labels are `OutsideCanvas` there. The panels charter shows the scene and leaves its `ui_tree` unchecked; a name in `KNOWN_DEVIATIONS` would hide the same finding in Play mode.
- The compare of a saved stress scene skips the children of the nodes a component fills (`EDITOR_GENERATED`; an editing editor makes none) and takes the defaults the writer adds to or leaves out of a transform (`EDITOR_ADDED_DEFAULTS`).

## The editor

How `/qa` and `/qa-loop` use the editor (`tools/qa/CLAUDE.md`, "The session"; the moves are `tools/qa/bagi_qa_editor.py`, which names every label the editor shows):

- **An editor starts editing:** no app is active until `play`, `stop` brings the scenes back and drops what was changed since, and the Save is refused in between. A charter that edits and saves stays in Edit.
- **No control method opens or reloads a scene.** The editor shows the selected app's scene; another one is opened during a `play` by the app's `reset`; "reload" is a fresh launch, and Save is a click on the Save button (or `scene_save`); whether there is anything to save is `editor_state` (`control-editor-api.md`): `dirty()` is the scene document's flag, `any_dirty()` also the node-file edits and the other panels. The active scene's nodes are read and written by path with `scene_tree`, `scene_get`, `scene_set` and `scene_set_node` (`control-scene-api.md`).
- **Save writes an overlay copy.** `QaSession` starts every editor with `--content-overlay=<out>/content-overlay` (also `replay` and every `shrink` probe, each on a folder of its own; a reload passes the first session's folder), so Save writes the file `editor_state` names (`scene_document(session)["file"]`) and never the checkout. The guard stays as the second line for what the overlay does not cover (the Generate panel's presets, an engine older than the flag): a file it had to restore is the finding `editor.content_file_written`. The executable must still be this checkout's (the content roots are compiled into it), and `git status --short` is checked at the end of the run.
- **A saved file holds more than the edits** (the live tree, the writer's defaults, a comment with `--` rewritten): `compare_scene_files` takes the app's allow lists, never a loose comparison.
- **The screenshot set takes the editor's panels** (`tools/stress/qa/editor_shots.py`, "Screenshots"): a scene is the crop of one panel's window at the one default layout (1920x1080), in the state of the edit charter (the node `Run` selected, `TransformComponent` open); `editor-files` is the Files panel with one config chosen, `editor-viewport` is taken in a `play`. It never clicks Save, and the session still guards the content file as the second line. What made two runs differ and is kept out of every picture: the status bar (a free control port each run, the frame rate), the pointer inside the window (hover colour, tooltip), the layout of an earlier run (the session's editor folder is a temporary one, and a headless run reads no `imgui.ini`); a panel that draws a clock or a counter (Profiler, Console, App) is not a scene.
- **A build without the editor** answers `status.runMode` Play: the charter is skipped (exit 77), not a finding.
- **A reproduction with `--editor` in its header never goes into the `Scenario folder`**: `be_add_app_scenario_tests` runs every `*.jsonl` there through `bagi_play.py`, which starts the app with the header's flags, so `--editor` reaches the app and `bagi_play.py` has no guard for the content file: one that clicks Save would write the checkout. The pytest `test_no_scenario_of_the_stress_folder_starts_the_editor` of `tools/qa/tests/test_stress_editor.py` fails for such a file. The regression test of a fix is a gtest (`SceneEditorSaveTest` is the pattern) and the plan `bug-<short>-repro.md` keeps the scenario and the command of the charter.

## Screenshots

A session's own pictures are `<out>/shots/<NN>-<label>.png` (`QaSession.shot(label)`: two frames after the last change, the manual clock, the long side 640). The skill looks at every one with the `Read` tool and says what it saw in the report; the pictures stay outside the repositories.

The optional set below is what `todo-loop` takes before / after pictures from (`tools/shots/CLAUDE.md`, "The screenshot set of an app"): the first fenced `json` block under this heading, with the keys `preset`, `targets`, `exe`, `command`, `scenes`, `sizes`, `defaultSize`. The engine's set is the editor's panels, taken by `tools/stress/qa/editor_shots.py` (each scene is the crop of one panel at the default layout, in the state of the edit charter; `editor-frame` is the whole window); a slice that changes how the editor looks writes `**Shots:**` with them, a slice of an app's own look has none and takes no pictures:

```json
{
  "preset": "macos-debug",
  "targets": ["BagiStress"],
  "exe": "BagiStress",
  "command": ["{python}", "{root}/tools/stress/qa/editor_shots.py", "--exe", "{exe}", "--label", "{label}", "--out", "{out}", "--scenes", "{scenes}", "--window", "{window}"],
  "scenes": {
    "editor-frame": "the editor window after a first start with the Scene Editor open: the node Run selected, TransformComponent open",
    "editor-hierarchy": "the Scene Editor's hierarchy of StressEntities",
    "editor-inspector": "the Scene Editor's inspector of the node Run: TransformComponent open",
    "editor-files": "the Files panel: the config folder open, one config chosen with its fields under the tree",
    "editor-viewport": "the Viewport panel showing the sprites scene at a small count"
  },
  "sizes": ["1920x1080"],
  "defaultSize": "1920x1080"
}
```

An app that has a set writes it as the block in the form (the app's command writes `{out}/{label}/<scene>.png`):

```jsonc
{
  "preset": "macos-debug",
  "targets": ["<App>"],
  "exe": "<App>",
  "command": ["{python}", "{root}/tools/<take-the-shots>.py", "--exe", "{exe}", "--label", "{label}", "--out", "{out}", "--scenes", "{scenes}", "--window", "{window}"],
  "scenes": {"<scene>": "what it shows"},
  "sizes": ["1920x1080"],
  "defaultSize": "1920x1080"
}
```

An app's block is fenced with `json` and no `c` after it: the reader takes the first `json` fence after the heading, so the form above is not one.
