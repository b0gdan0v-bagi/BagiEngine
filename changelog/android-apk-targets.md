# Android: build targets that make a signed APK of a game or BagiDemo from BagiTodo Builds, private or published on engine.bagiz.dev

- Version: 0.31.9
- Entry: android-apk-targets
- Date: 2026-11-28
- Bump: patch

## Added
- `tools/mobile/apk_target.py --target <Game> [--publish <page>]`: the command of an APK row of `## Build targets` (BagiTodo Builds). It builds Android Release, signs it with the game's own key from the `.env` of the main checkout (`BAGI_APK_*`), sets the version code to the commit count and prints `BUILD_VERSION=`. With `--publish` it refuses a `todo/` branch and a commit without a green alltests run, then uploads the APK to an app page of engine.bagiz.dev for approved accounts.
- The engine's rules carry the rows `engine-demo-apk` and `engine-demo-apk-publish`; `NEW_GAME.md` says how a game adds its own.
- A site target of `web/targets.json` takes `access` (`open` or `approved`, default `open`); every upload sends it as `X-Expected-Access`, so the site refuses a page whose rule differs.

## Changed
- `build_and_deploy.py` run from a worktree reads `ENGINE_SITE_UPLOAD_TOKEN` from the `.env` of the repository's main checkout.
