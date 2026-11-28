# Mobile: an APK build starts alltests in the background, so Publish finds the result

- Version: 0.31.13
- Entry: apk-build-starts-alltests
- Date: 2026-11-28
- Bump: patch

## Added
- `tools/alltests/alltests.py --wait`: a run that finds the work folder held waits for the run ahead instead of failing, and when the commit has a result by then it reports that result and its exit code without a second run. `alltests.lock` now holds the commit with the pid. Adapt: nothing.

## Changed
- `tools/mobile/apk_target.py` without `--publish` starts the full test run of the built commit as a detached process once the APK is ready (not for a `todo/` branch, a commit with a result or a run already going; output in `~/.cache/bagi-alltests/<repository>/background.log`), and `--publish-file` runs alltests with `--wait`, so BagiTodo's Publish takes the build's result instead of a second run. Both name the main checkout as the repository. Adapt: nothing; a game's APK row passes `--area <area>` in its `Command` too, so the build's run files its entries in the game's area.
