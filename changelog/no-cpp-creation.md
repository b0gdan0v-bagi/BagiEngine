# No C++: the editor as a native app, a project player, your own agent

- Version: 0.50.0
- Entry: no-cpp-creation
- Date: 2026-12-14
- Bump: minor

## Added
- `BagiPlayer` and project folders: a game made only of content and Luau scripts runs from a folder with a
  `project.xml` manifest (start scene, content version); templates to start a new project from, and
  File > New game / Open project... in the editor.
- The editor as a native app: `export.py --app` makes `BagiEngine.app` on macOS and a folder and zip on
  Windows, with their content; the app keeps every write outside itself and checks `ReleaseConfig.xml`'s
  address for a newer release.
- MCP in the editor itself (`McpServer` over the control API, HTTP on localhost): a person's own agent
  connects to the editor on their machine with no server; script tools over MCP, and a guide written for
  a foreign model.
- `nocpp.py` and ctest `BagiEditorNoCppSmoke`: the end-to-end check of a person without C++ making a small
  game in the packaged editor, and a `/qa` charter for it.
- `ChildProcess`, `StartDetachedProgram`, `HttpServer` / `HttpRequest` / `HttpResponse` in the engine.

## Changed
- The content migration is C++ (`BECore/Migrate/`, the program `BagiMigrate`); the engine migrates an older
  project it opens in its own process, and `tools/migrate/migrate.py` builds and runs `BagiMigrate`.
  Adapt: a game's CI that runs `migrate.py --check` builds first.
- `FindEngineScript` and `EnginePython` moved to `BECore/Utils/EngineTools.h`; the editor's header still
  includes it. Adapt: nothing, or include the BECore header.

## Breaking
- The Python steps of `tools/migrate/steps/` and its `--steps` option are gone: a game's own migration step
  is a C++ source added to the game's `BagiMigrate` with a `MigrationStepRegistrar`.
  Adapt: port a game's Python steps to C++ (`src/Modules/BECore/Migrate/CLAUDE.md`).

## Migration
- Content version: 8
