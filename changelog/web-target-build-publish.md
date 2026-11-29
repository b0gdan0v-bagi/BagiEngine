# Web: a web target is built in BagiTodo's Builds worktree and its same package published later (web_target.py, keep: rows)

- Version: 0.31.17
- Entry: web-target-build-publish
- Date: 2026-11-29
- Bump: patch

## Added
- `tools/web/web_target.py --target <name>`: builds a target of `web/targets.json` in the current folder (Builds' clean worktree at the chosen commit, no fetch of `origin/<base>`) and leaves its package as one tar under `build/web-target/`; `--publish-file [tar]` (no path: `TODO_PUBLISH_FILE`) sends exactly that tar to a site page or a Railway service behind the alltests gate. The Emscripten SDK of the main checkout is used when its submodule commit is the worktree's. Adapt: a game adds a `keep:` row to `## Build targets` (`NEW_GAME.md`).
- `tools/alltests/publish_gate.py`: the alltests gate of a publish (a commit without a result gets the full run started or waited for, red refuses), shared by `apk_target.py` and `web_target.py`. Adapt: nothing.
- The engine's row `engine-demo` (`keep:build/web-target/engine-demo.tar` with a Publish cell). Adapt: nothing.

## Changed
- `build_and_deploy.py --target --deploy` stays for a hand run; `DEPLOY.md` says which to use. Adapt: a game's deploy-in-the-build row (Artifact `url:`) moves to a `keep:` row with a Publish (Mahjong: `mahjong-web-rows-keep`).
