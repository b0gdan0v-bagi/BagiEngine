# alltests: a suite run (--suite apk) recorded apart, and an APK is gated by it where the repository declares it

- Version: 0.31.20
- Entry: alltests-apk-suite
- Date: 2026-11-29
- Bump: patch

## Added
- `alltests.py --suite <name>`: the same run with the test preset `<preset>-<name>` (a smaller set; `all` is refused, a suite that runs no test is an error). Its records live under `suites.<name>` of the results file with their own `failing`; a green full record answers for every suite, a suite's record never for the full run, the format number is unchanged. `/alltests suite=<name>`. Adapt: nothing; a game that wants a smaller gate for its APK declares the test preset `<p>-apk`.

## Changed
- `apk_target.py` (build, `--publish`, `--publish-file`) and `publish_gate.py`: an APK is gated by the suite `apk` when the checkout declares the test preset `<p>-apk` (`macos-debug-apk` on macOS), else by the full run as before; the build's background run is the suite's (`background-apk.log`). Web and rooms deploys still ask for the full run. Adapt: nothing (Mahjong: `mahjong-tests-apk-suite`).
