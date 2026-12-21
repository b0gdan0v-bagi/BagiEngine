# The product a repository ships is an App, no longer a game; the mode that runs it is Play

- Version: 0.61.0
- Entry: neutral-app-names
- Date: 2026-12-21
- Bump: minor
- Content version: 9

## Added
- `python3 CI/scripts/check_removed_names.py --table` prints the full rename table, old name to new; ctest `BagiRemovedNames` keeps the old names out of the engine.

## Changed
- `IApp::GetSceneName()` is no longer pure virtual: an app without a scene leaves it out.

## Breaking
- No old name has an alias. Adapt: follow the whole table of `python3 engine/CI/scripts/check_removed_names.py --table`; the bullets below are its main rows.
- C++: `IGame`, `IControllableGame`, `GameManager`, `GameControl*`, `GameEditorTools`, `GameTool*`, `GamesConfig` are `IApp`, `IControllableApp`, `AppManager`, `AppControl*`, `AppEditorTools`, `AppTool*`, `AppsConfig`; the module and include root `Games` stay. Adapt: rename them in the app's code.
- Play mode: `RunMode::Game`, `GamePause`, `--game`, `--test-games` and the commands `game.play`, `game.pause`, `game.step`, `game.timeScale` are `RunMode::Play`, `PlayPause`, `--play`, `--test-apps` and `play.*`. Adapt: change the code, launch configurations and scripts that name them.
- CMake: `be_add_game_*`, `GAME_ROOT`, `GAME_WEB_ROOT`, `GAME_NOTICES` are `be_add_app_*`, `APP_ROOT`, `APP_WEB_ROOT`, `APP_NOTICES`. Adapt: rename every one; CMake ignores an unknown argument, so a left-over `GAME_ROOT` changes the build without a message.
- The control protocol is version 2: the root `game`, `list_games`, `switch_game`, the error `no_active_game` and the answers' key `game` are `app`, `list_apps`, `switch_app`, `no_active_app` and `app`. Adapt: update clients, Luau scripts (`bagi.root("app")`) and `bind="app"` of panels; an old name is refused.
- Python tools: `GameSession`, `GameProcess`, `launch_game`, `game_log`, the module `game_process`, the key `game` of the arena project and of `web/targets.json`, and the option `--game` that names an executable are `AppSession`, `AppProcess`, `launch_app`, `app_log`, `app_process`, `app` and `--app`; ArtGen's `--game-root` is `--app-root`. Adapt: rename them in the app's tools, pipelines and CI.
- `NEW_GAME.md` is `NEW_APP.md`. Adapt: fix links to it.

## Migration
- `python3 engine/tools/migrate/migrate.py <app folder>`: step 8 to 9 rewrites bindings documents, panel assets, `ApplicationConfig.xml` and `.jsonl` scenarios and replays, and renames `GamesConfig.xml`, `GameWidgetsConfig.xml`, `GameParticlePresets.xml` and `GameFieldHelpConfig.xml`.
