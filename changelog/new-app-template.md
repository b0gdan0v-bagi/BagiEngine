# One command writes a new app in a repository of its own

- Version: 0.65.5
- Entry: new-app-template
- Date: 2026-12-21
- Bump: patch

## Added
- `tools/newapp/new_app.py <folder>` writes a running app: the engine as a submodule, presets, an `IApp` with a scene, a sprite and a button, a component with its test, a licence, a README and the linked skills. It asks for what it was not given, or takes everything from options with `--no-input`; it never commits or pushes.
- The todo store is optional for a new app: only `--todo-area` writes the files that need it.
- The ctest `BagiNewAppBuild` (label `extended`) and a step of the GitHub workflows generate an app and build it.

## Changed
- `NEW_APP.md` covers only what the script leaves to a person.
- `/sync` reads the area of an app from an `app` row of its `todo-project.md`; an older `game` row still works.
- The web shell page no longer gets a raw NUL byte from emcc's HTML minifier.
