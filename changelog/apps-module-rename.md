# The module Games is Apps, and tools/web/web_game.py is web_app.py

- Version: 0.63.0
- Entry: apps-module-rename
- Date: 2026-12-21
- Bump: minor

## Changed
- `check_removed_names.py --table` and ctest `BagiRemovedNames` also cover the old names of the module, the script and the two rules files.

## Breaking
- C++ and CMake: the module `Games` is `Apps`: the folder `src/Modules/Apps/`, the target `AppsModule`, the include root `<Apps/...>`; there is no forwarding header and no old target. Adapt: replace `#include <Games/...>` with `#include <Apps/...>` and `GamesModule` with `AppsModule` in the app's code and CMake; `ISeatedGame`, `SeatedGameRegistry` and `GameTime` keep their names.
- Python: `tools/web/web_game.py` is `tools/web/web_app.py`. Adapt: rename it in the app's scripts, docs and CI.
- The rules files `games-replay.md` and `games-editor-tools.md` in `.claude/rules/` are `apps-replay.md` and `apps-editor-tools.md`. Adapt: fix links to them.
