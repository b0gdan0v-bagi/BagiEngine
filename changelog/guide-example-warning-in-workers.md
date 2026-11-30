# GuideExamplesTest: the UI screen case warns in the worker folders and passes in the main checkout; every baseline hides it

- Version: 0.31.31
- Entry: guide-example-warning-in-workers
- Date: 2026-11-30
- Bump: patch

## Changed
- `GuideExamplesTest` gives the engine an absolute path of the guide's example screen and fails when the screen did not load: with a ccache `base_dir` (the worker folders) `__FILE__` is relative to the build folder, and `FileSystem` refuses a path with `..`, so the case warned there and passed in the main checkout (`.claude/rules/tests-module.md`). Adapt: a game test that reads the source tree through `__FILE__` makes the path absolute first.
