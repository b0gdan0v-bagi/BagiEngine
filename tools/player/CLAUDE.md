# tools/player

`BagiPlayer` is the generic app: it runs a **project folder** of data and scripts, so making an app needs no C++. `projects/sample/` is the worked example.

```bash
cmake --build --preset macos-debug --target BagiPlayer
build/macos-debug/bin/BagiPlayer --project=tools/player/projects/sample          # the editor on the start scene
build/macos-debug/bin/BagiPlayer --project=tools/player/projects/sample --play   # plays it
```

Without `--project` the one scene of `config/SceneConfig.xml` here says how to open one. A relative `--project` is relative to the current directory.

A person makes one in the editor with File > New app... and opens one with File > Open project... (`src/Widgets/Projects/CLAUDE.md`). An agent makes a project with the MCP tool `project_new`, empty or from a template ("Templates"), and opens it with `launch_app(project=)` (`tools/control/CLAUDE.md`, "The MCP server"); the MCP guide topic `project` is its recipe. What a foreign agent reads about the format of a folder is the guide topic `format`, which every MCP server serves: a change of the manifest, of who writes the versions or of what an open does goes there too.

## A project folder

| Path | What |
|------|------|
| `project.xml` | the manifest: `<project name="..." startScene="..."/>`, both required, and optionally `engineVersion`, `contentVersion`, `description`; read strictly (`BECore/FileSystem/ProjectFolder.h`). A folder without one is no project and the program exits, as for content of another version (`src/Modules/BECore/FileSystem/CLAUDE.md`, "Project folder") |
| `config/SceneConfig.xml` | the scenes; it replaces the player's file as a whole |
| `config/` | node files (`nodes/`), bindings documents and every other config |
| `assets/` | pictures, sounds, `.ui.xml` screens, scripts (`scripts/*.luau`) |

**The versions** are written by whatever saves: `project_new`, a save of content into the open project (scenes, configs, node files, `script_write`; `NoteProjectFileWritten`) and `tools/migrate`. A play writes nothing, and nobody edits them by hand.

**An older project** is migrated when it is opened, by the program itself (no Python), the originals kept under `.bagi-backup/`; a newer one is refused with "update the editor" (`src/Modules/BECore/FileSystem/CLAUDE.md`, "Project folder").

The folder is the top content root (`src/Modules/BECore/FileSystem/CLAUDE.md`, "Project folder"): a file there replaces the engine's of the same virtual path, program configs (`ApplicationConfig.xml`, ...) included, so a project holds content and none of those. The editor saves into the folder; `--content-overlay` still wins. Content files carry `contentVersion` as any other (`tools/migrate/CLAUDE.md`).

## Templates

`templates/<id>/` are ordinary project folders that `project_new(template=)` and the editor's "New app" dialog (`CreateProjectFromTemplate`, `BECore/FileSystem/ProjectTemplates.h`) copy, each with a new `project.xml` (name, the template's start scene, the current versions); entries whose name starts with a dot are not copied, and a new project gets the agent files (`.mcp.json`, `opencode.json`, `.gemini/settings.json`: environment variables of the shell, no token; `AGENTS.md` and `CLAUDE.md`: the note for an agent) from code, in the dialog and in `project_new` alike (`BECore/FileSystem/CLAUDE.md`, "Project folder"). The manifest's `name` and `description` are what a person chooses by. They lie outside the content roots' `config/` and `assets/`, so no open project sees their files.

| Id | What |
|----|------|
| `empty` | what `project_new` writes without a template, byte for byte |
| `lanterns` | Lantern Row: a puzzle on one UI canvas, its rules in one script |
| `rain-barrel` | Rain Barrel: scene nodes (the barrel, a pool of drops) moved by a script in `fixedUpdate`; the rain is a fixed table |
| `echo-bells` | Echo Bells: a sequence of lit buttons to repeat, played by a script's own clock; the tune is a fixed table |

An app template is data and scripts only, with its own names and art, a script on the node `Screen`, a fixed pool of nodes and elements (a script makes none) and an end reachable with buttons alone. A new one adds its row here, its line in `project_new`'s docstring and in the MCP guide topic `project`, and how it is played to `tests/player_smoke.py` (`TEMPLATE_GAMES`); `PlayerTests` checks every folder for its content version, clean load and layout on the size matrix.

## The app

`ProjectGame` is the only `IApp`. Its name, which `list_apps` answers, is the manifest's, and `startScene` is the scene a run of the app starts with. The manifest is the open project's, else the one in the highest content root (an app packaged from a project, `src/Modules/BECore/FileSystem/CLAUDE.md`, "Content roots and layers"); without either the app is `Player`. The editor's Play runs the open scene instead (`PlaysOpenScene()`).

The control method `reset` starts the run again (`PlaySession::RestartRun`): the game keeps what every loaded scene held as it started and brings that back, the scene it started on shown. So it is no reload of the files: what an editor had not saved at Play is still there.

**Scenes are switched from data.** A bindings document names the app as a level and calls it, and each scene that needs it holds a `BindingsComponent` with that document:

```xml
<context app="ProjectGame"/>
<binding id="play" on="ActionEvent" when="event.action == 'SamplePlay'" call="app.ShowScene" args="'Level'"/>
```

A control client shows a scene with `call_method {root: "app", method: "ShowSceneNamed", arguments: {name}}`: `ShowScene` takes a `PoolString`, which a client may not intern.

## Scripts

A `ScriptComponent` of the project's scenes runs a Luau file of `assets/scripts/`, with no build step. A script switches scenes by `bagi.root("app"):ShowSceneNamed(name)`; `ShowScene` refuses it with `interning`. The lifecycle, hot reload and the `script_*` methods are those of `src/Modules/LuauHost/CLAUDE.md`, and a `script_write` goes into the project. What a script keeps in `bagi.store` is in the person's folder, one store per project, so the player and the editor share it (`src/Modules/BECore/Save/CLAUDE.md`, "The script store").

## Cook

`--cook=DIR` with `--project` writes the project's configs as the last `layer<k>` of `DIR`. Bindings documents stay XML: the program cannot know their names in advance. Scripts are assets, which are not cooked.

## An app from a project

On macOS `python3 tools/export/export.py build --project <folder> --config release --app --play` builds this program and makes `<folder>/dist/<Name>-app/<Name>.app` and its zip: `BagiPlayer` renamed after the project, in Play mode, over a copy of the folder's content (`tools/export/CLAUDE.md`, "A project's app"). On Windows the same command makes `<Name>/<Name>.exe` and `<Name>-windows-x64.zip` there (`tools/export/windows/CLAUDE.md`, "A project's app"). `--platform web` in place of `--app --play` makes its web page, on macOS or Windows (`tools/export/web/CLAUDE.md`).

`--platform android` in place of `--app --play` makes an APK, on macOS or Windows with the Android SDK, its NDK and a JDK (`tools/export/android/CLAUDE.md`), and with none of the three out of a ready Android player (same doc, "From a ready player"). A project may hold `android/app.json` and `android/icon.png` for it (the docstring of `tools/export/android_project.py`); permissions and features come from its `permissions.json`.

The downloaded macOS editor makes the same app with its Export button, and a project's web page and APK, out of its own package, with no compiler, no Python, no SDK and no JDK (`src/Widgets/Export/CLAUDE.md`, "The export without the script"); the last two need the package to carry their players.

## Web page

```bash
python3 tools/web/build_and_deploy.py --app BagiPlayer --preset web-editor   # build/web-editor-dist; no deploy target exists
python3 tools/web/serve.py --root build/web-editor-dist --host 127.0.0.1
```

The page of one project folder is the export's instead: this program built with `BAGI_PLAYER_WEB_BARE=ON`, which packs no project and loads the one beside the page (`tools/export/web/CLAUDE.md`).

The page built above has the editor and opens `projects/sample`, packed into it (`web/CLAUDE.md`, "A packed project"); it cannot open another folder. A save does not write the packed project: it goes to the page's edit layer in the browser (IndexedDB), so it outlives a reload and a new build of the page, and stays on top of the new content until it is discarded. The packed script runs on the page, and a `script_write` goes to the same layer; nothing watches files there, so a file changed by other means is read by `script_reload` or by a Stop and a new Play. The export of those edits (`tools/webedit`) makes a package for an app's checkout, not for a project folder.

## Tests

The smokes work below a folder with Cyrillic letters and a space (`smoke_work_folder` of `tests/player_smoke.py`), ASCII on Windows until `windows-utf8-args` is fixed: a path the program cannot take in such a folder is a defect.

`PlayerTests` (`tests/`) loads the sample and the templates from the source tree through the player's types, clicks their buttons and runs their scripts.

ctest `BagiPlayerControlSmoke` (`tests/player_smoke.py`) drives the real executable on copies of the sample in a temp folder: the cook, the refused folder, the play, that a `TestsConfig.xml` an older app left does no harm, the sample's script and its hot reload (`script_write`, an edit of the file from outside), the editor's saves and script writes, which must leave the checkout alone, the migration of an older copy on open, the recipe of the MCP guide topic `project` on a new project (its script is the project's first) and the script guide (`bagi_scripts`) of that program, a new project of each app template, played, and one made through the "New app" dialog. A build without the editor (`macos-profile`) leaves out what needs an editor session, each named as SKIPPED in `ctest -V`, and checks the migration in the Play run mode. `BagiPlayerCookVerify` cooks the player's own content, with no project.

ctest `BagiEditorAppSmoke` (`tests/app_smoke.py`, macOS, label `extended`) makes the app of `tools/export` from the build and runs it as a friend's Mac would, so what only a bundle has is checked: the search paths, the Metal overlay (it runs with no Vulkan driver visible), the writes outside the sealed bundle. It needs a window session and `slangc`.

ctest `BagiEditorFlatAppSmoke` (the same script with `--flat`, macOS and Windows) does so for the flat folder of the Windows package, made from the host's build: on a Mac it runs the C++ rules a Windows PC will, with the package folder as the working folder, and says nothing about Windows itself (its libraries, its imports, a window).

ctest `BagiEditorChatAppSmoke` (the same script with `--chat`, macOS, label `extended`) makes the app as the pipeline `macos` does (`export.py --app --chat`) and clicks nothing: the app must log `Editor workspace: Chat` and `Editor layout: Desktop` and no `MCP: listening` line. The other smokes make the app without `--chat`.

ctest `BagiPlayerProjectAppSmoke` (the same script with `--project-app`, macOS, label `extended`) makes the app of a project folder ("An app from a project") from an older copy of the sample and plays it as a friend's Mac would, started with no flag that names a project.

ctest `BagiEditorExportSmoke` (the same script with `--editor-export`, macOS, label `extended`) makes the editor's app, runs `export.start` in it on the friend's environment with such a copy open, and plays the app that came out in the same way. It then exports the copy as its web page and fetches it from the server of `export.run`, and as its APK, whose signature, content and manifest it reads back. The web and Android players the app carries there are made up, so no Emscripten and no Android SDK are needed and neither a browser nor a phone runs the result: `tools/web/tests/project_page_smoke.py` plays a real page, a real APK is tried on a phone or the emulator by hand.

The five are registered only in a build with the editor, so not in `macos-profile`: there a package of the editor has nothing to check, and a skipped smoke test reddens a full run (`tools/alltests`).

`--app <bundle or BagiEngine folder>` runs the same on a package that exists, a release one among them, on a copy.

ctest `BagiPlayerWindowsProjectSmoke` (`tests/windows_project_smoke.py`, Windows, label `extended`) makes the Windows zip of such a copy, with an icon of its own, by the real release export and plays it as a friend's PC would ("An app from a project"). It is the only check that Windows loads an executable whose resources the export has rewritten. It needs no editor in the build; the export makes its own.
