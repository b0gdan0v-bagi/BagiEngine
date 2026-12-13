# tools/player

`BagiPlayer` is the generic game: it runs a **project folder** of data alone, so making a game needs no C++. `projects/sample/` is the worked example.

```bash
cmake --build --preset macos-debug --target BagiPlayer
build/macos-debug/bin/BagiPlayer --project=tools/player/projects/sample          # the editor on the start scene
build/macos-debug/bin/BagiPlayer --project=tools/player/projects/sample --game   # plays it
```

Without `--project` the one scene of `config/SceneConfig.xml` here says how to open one. A relative `--project` is relative to the current directory.

## A project folder

| Path | What |
|------|------|
| `project.xml` | the manifest: `<project name="..." startScene="..."/>`. Both are required and read strictly (`BECore/FileSystem/ProjectFolder.h`); a folder without one is no project and the program exits |
| `config/SceneConfig.xml` | the scenes; it replaces the player's file as a whole |
| `config/` | node files (`nodes/`), bindings documents and every other config |
| `assets/` | pictures, sounds, `.ui.xml` screens |

The folder is the top content root (`src/Modules/BECore/FileSystem/CLAUDE.md`, "Project folder"): a file there replaces the engine's of the same virtual path, program configs (`ApplicationConfig.xml`, ...) included, so a project holds content and none of those. The editor saves into the folder; `--content-overlay` still wins. Content files carry `contentVersion` as any other (`tools/migrate/CLAUDE.md`).

## The game

`ProjectGame` is the only `IGame`. Its name, which `list_games` answers, is the manifest's (`Player` without a project), and `startScene` is the scene it shows.

**Scenes are switched from data.** A bindings document names the game as a level and calls it, and each scene that needs it holds a `BindingsComponent` with that document:

```xml
<context game="ProjectGame"/>
<binding id="play" on="ActionEvent" when="event.action == 'SamplePlay'" call="game.ShowScene" args="'Level'"/>
```

A control client shows a scene with `call_method {root: "game", method: "ShowSceneNamed", arguments: {name}}`: `ShowScene` takes a `PoolString`, which a client may not intern.

## Cook

`--cook=DIR` with `--project` writes the project's configs as the last `layer<k>` of `DIR`. Bindings documents stay XML: the program cannot know their names in advance.

## Tests

`PlayerTests` (`tests/`) loads the sample from the source tree through the player's types and clicks its buttons.

ctest `BagiPlayerControlSmoke` (`tests/player_smoke.py`) drives the real executable on copies of the sample in a temp folder: the cook, the refused folder, the play and the editor's saves, which must leave the checkout alone. `BagiPlayerCookVerify` cooks the player's own content, with no project.
