# CI builds of the engine are never incremental: its pipelines keep no build folder

- Version: 0.45.21
- Entry: ci-engine-keep-build
- Date: 2026-12-10
- Bump: patch

## Changed
- `pipelines.toml`: the jobs that build (`demo.web`, `demo.apk`, `desktop.*`, `windows-tests.tests`) keep `build/` between CI runs (`desktop.*` and `windows-tests` also `.venv/`), so a run compiles only what changed; `bagi-ci run <pipeline> --clean` builds from nothing (`tools/CLAUDE.md`, "keep"). An older `bagi-ci` refuses the file. Adapt: a game's `pipelines.toml` may add `keep = ["build/"]` to its building jobs once its runners are on the new `bagi-ci` (a folder inside `engine/` cannot be kept).
