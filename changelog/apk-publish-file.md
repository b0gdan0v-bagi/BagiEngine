# APK publish: BagiTodo's Publish button puts the tested APK on the site, running a missing alltests itself

- Version: 0.31.12
- Entry: apk-publish-file
- Date: 2026-11-28
- Bump: patch

## Added
- `tools/mobile/apk_target.py --publish <page> --publish-file [APK]` (no path: `TODO_PUBLISH_FILE`) uploads an APK that is already built and signed, so the file the owner tried on a phone is the one published; it refuses a `todo/` branch, a worktree whose HEAD is not `TODO_BUILD_SHA` and a red alltests result, and a commit with no result gets the full test run started first (`--area` names the todo area of its entries). The last line is `published: <url> (<versionName>)`. Adapt: a game with an APK target adds the cell `Publish` to its row (`NEW_GAME.md`).

## Changed
- `## Build targets` of the engine's rules has a fifth column `Publish`, the command of BagiTodo's Publish button; `engine-demo-apk` carries it and the row `engine-demo-apk-publish` is gone. Adapt: a game drops its `<name>-apk-publish` row for the `Publish` cell of `<name>-apk`; `--publish` without `--publish-file` still builds and uploads in one go.
