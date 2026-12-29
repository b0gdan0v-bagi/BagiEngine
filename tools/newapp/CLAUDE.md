# tools/newapp

`new_app.py` writes a new app in a repository of its own from `template/`; its docstring is the usage, `NEW_APP.md` is what a person still does around it.

## Contract

- **The template is the one of the engine the app carries** (the cloned submodule, or the `--engine-link` folder), not of the checkout that runs the script, so template and API match. A change here reaches a new app only from a branch that holds it.
- **Nothing the engine holds is copied into `template/`**: `.clang-format`, `.gitattributes` (without the lines from the root, which name engine paths), `.claude/settings.json` and `config/ApplicationConfig.xml` (with `mode="Play"`) are taken from the engine at generation; the skills and agents are links.
- **The script never commits or pushes**, so no commit is made under an identity nobody checked.
- **The todo store is optional**: without `--todo-area` the app has nothing that needs it.
- The generated code and texts say "app" for the product.

## The template

`template/` mirrors the app's tree:

- `@Name@` in contents and `__Name__` in paths are placeholders; an unknown one is an error. `@IfTodo@` / `@IfNoTodo@` to `@EndTodo@` / `@EndNoTodo@`, each on a line of its own, keep lines with or without a todo area.
- A text file ends in `.in`, stripped on output, so no check of the engine reads it as code or as a `CLAUDE.md`. Any other file is copied byte for byte.
- `gitignore`, `clang-format-ignore`, `env.example` and `claude/` become dot names: git and Claude Code would act on them inside the engine.
- `licenses/` gives `LICENSE`, `todo/` is written only with a todo area.
- The sorted `#include <...>` blocks of the written C++ are sorted again for the name, since where the app's own headers belong depends on it: format a change in a generated app and copy it back.
- **No `.mcp.json`:** the MCP server that `content-edit` uses is started by a venv interpreter whose path differs per OS (`tools/control/CLAUDE.md`, "The MCP server"), so the app's `README.md` gives the line that registers it.
- **The content files are outside `tools/migrate`** (they end in `.in`). After a content version bump generate an app (`--engine-link .`), run `python3 tools/migrate/migrate.py <app>` and copy the changed files back, the name turned back into `@Name@`.

## Tests

| Test | What |
|------|------|
| `tests/test_new_app.py`, ctest `BagiNewAppScript` | the script, over a small local engine repository: no network, no build |
| `tests/build_app_test.py`, ctest `BagiNewAppBuild` (label `extended`, not registered in a sanitizer, coverage, profiler or single-thread build, as it builds a plain Debug app all the same; a step of the GitHub workflows) | the app of this working tree: built, its tests run, the engine's source checks |

Neither runs the submodule path against the real engine, nor the web build: after a change of either, make an app with `--engine-url . --engine-branch <this branch>` and build it (the nested submodules need the network).
