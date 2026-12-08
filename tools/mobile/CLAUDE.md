# tools/mobile — APKs and runs on a phone

`apk_target.py` is the command of an APK build target (below, "Build targets"). `android_apk.py` (standard library only) packs the APK of a game from an `android-*` build and runs it on a device or an emulator. The build side, the bundle and the overlay are in `mobile/CLAUDE.md`.

```bash
cmake --preset android-debug && cmake --build --preset android-debug --target BagiDemo
python3 tools/mobile/android_apk.py build --manifest build/android-debug/android/BagiDemo.json      # build/android-debug/apk/BagiDemo.apk
python3 tools/mobile/android_apk.py run --apk build/android-debug/apk/BagiDemo.apk --screenshot <scratch>/demo.png
```

**build** options: `--out`, `--package` (default `dev.bagi.<target without Bagi, lower case>`), `--label`, `--version-code` (prints `BUILD_VERSION=<code>`, the line BagiTodo's Builds page reads), `--version-name`, `--orientation landscape|portrait|all`, `--keep-symbols`, `--keystore <file> --key-alias <alias>` with the passwords in environment variables (`--store-pass-env`, default `BAGI_KEYSTORE_PASSWORD`; `--key-pass-env`, default the store's), never on the command line: `apksigner` gets them through `env:`. Without `--keystore` the SDK's debug key (`~/.android/debug.keystore`, made when missing). The work folder `<apk>.work/` beside the APK holds the steps (bundle, classes, dex, resources). An APK over 64 MB (what the todo store takes) is a warning.

**run** installs (`adb install -r -d`), stops and starts the app, reads logcat (`Bagi`, `SDL`, `AndroidRuntime`, `linker`) until the engine's `Run mode: ...` line or a failure line (an engine Error or Fatal, a Java crash, a missing library, a start-up failure of `src/main.cpp`), waits two frames' worth, takes a screenshot with `--screenshot`, and checks the process still runs. `--device <serial>` picks one of `adb devices`. `--lifecycle` then presses Home (the engine logs `Lifecycle: entering the background` and the process lives), starts the app again (`back in the foreground`) and presses Back (`Back with no handler`, then SDL's `onDestroy()`): Android may keep the process cached after it, so the end of the activity is the check, not the process; a start after that is a new process (seen on the emulator).

**pull** `--package <name> --file <name> --out <file>` copies a file of the app's storage (the working folder: `engine.log`, `profiler-trace.json`) through `adb exec-out run-as`, which needs a debuggable APK: `build --debuggable`, or any `android-debug` build (aapt2 `--debug-mode`).

**The frame stats on a phone:** preset `android-release-stats` (Release with the light profiler, no allocation counts), three fingers on the screen show and hide the overlay (`ProfilerTouchToggle`), a tap on its `Save trace` line writes `profiler-trace.json` into the app's storage, `pull` brings it back, `tools/perf/trace_summary.py` reads it.

`-d` lets a check of an older version code go over a newer one. Exit codes of all three: 0 ok, 1 a failure (one line names it), 2 a bad argument, 77 no SDK, JDK, tool or device. The SDK is `--sdk`, `ANDROID_HOME`, `ANDROID_SDK_ROOT` or the usual folder; the newest `build-tools` and `platforms` are used.

## Build targets

`apk_target.py --target <Game>` is the `Command` of an APK row of `## Build targets` (BagiTodo's page Builds, the owner's decisions of 2026-11-28): it leaves the APK with BagiTodo (Install for the owner). The row's `Publish` cell, `apk_target.py --target <Game> --publish <page> --publish-file`, is what the Publish button runs once the owner has tried that APK on a phone: it puts the same file on an app page of engine.bagiz.dev (`PUT /api/v1/apps/<page>`, `tools/web/site_upload.py`), where every account the owner approved downloads it; the site keeps the newest and the two before it. It runs in the root of the game's repository: `cmake --preset android-release`, the build of the target, then `android_apk.py`'s packing, stripped and signed with the game's own key; the APK is `build/android-release/apk/<Game>.apk`.

- **Secrets** come from the environment or the `.env` of the repository's main checkout, found through git, since BagiTodo builds in a worktree it cleans each time: `BAGI_APK_KEYSTORE` (relative to that checkout or absolute), `BAGI_APK_KEY_ALIAS`, `BAGI_APK_STORE_PASSWORD`, `BAGI_APK_KEY_PASSWORD` (default the store's), and for a publish `ENGINE_SITE_UPLOAD_TOKEN`. The `.venv` of that checkout is linked into the worktree before the configure, as alltests does: the Python cmake falls back to lacks the reflection generator's packages. One key per game: the same key must sign every later version, or a phone refuses the update. Nothing of them is printed.
- **Version code** is `git rev-list --count HEAD` (grows with the base branch, no store to ask); the version name `<code>-<short sha>`; `BUILD_VERSION=<code>` is the last line.
- **Publish** refuses a `todo/` branch and a commit without a green test run (`tools/alltests/publish_gate.py`, over the gate of the web deploy); the site refuses a version code that is not above its newest. An APK over 64 MB (the store's limit) fails.
- **The run that gates an APK** is the suite `apk` (`tools/alltests/CLAUDE.md`) when the repository declares the test preset `<p>-apk` (`<p>` the default preset of the OS: `macos-debug-apk`), visible, in its `CMakePresets.json` or an included file; else the full run. So a game chooses what its APK needs; a green full run always satisfies the gate. `--publish`, `--publish-file` and the build's run each read the presets of the checkout they run in, so a commit from before the preset keeps the full run.
- **The build starts the tests.** A build without `--publish` whose commit has no result that gates it and no run going that gives one (a full run or one of its suite) starts that run once the APK is ready, as a process in a session of its own that the command does not wait for (BagiTodo hands the APK over when the command ends), so the tests run while the owner tries the APK. Its output is `~/.cache/bagi-alltests/<repository>/background.log` (`background-apk.log` for the suite: a web build of the same commit may be writing the full run's); a `todo/` branch starts none (it is never published), nor does `--no-tests` (a pipeline has the run as a job of its own). `--area` names the todo area of the run's entries (`engine` by default; a game names its own).
- **`--publish-file [APK]`** (no path: `TODO_PUBLISH_FILE`) neither builds nor signs, so the bytes the phone tested are the ones published; it refuses a worktree whose HEAD is not `TODO_BUILD_SHA`. A commit with **no** result that gates it (for the suite, a red full run is none) gets `alltests.py --wait`: it waits for the build's run (or any run that holds the work folder) and takes its result, or runs the tests itself when none gives one. A red result, recorded before or by that run, refuses and is not run again (the same commit fails the same way). BagiTodo allows an hour for the whole command.
- Both runs name the repository's **main checkout** as `--repo`, not BagiTodo's worktree: its `.env` holds the token the run's todo CLI files entries with, and it outlives the worktree. Its last line is `published: <url> (<versionName>)`, which BagiTodo reads; any refusal is one `error: not published: ...` line.
- `--publish` without `--publish-file` still builds, signs and uploads in one go, for a hand run.
- A game adds its rows the same way with `python3 engine/tools/mobile/apk_target.py ...` (`NEW_GAME.md`).

## A source the compiler does not finish

```bash
python3 tools/mobile/compile_limit.py --build build/android-release      # in a game: engine/tools/mobile/compile_limit.py
```

Run it after a new NDK, after a change of the Release flags and when an Android build seems stuck. It compiles every source of `<build>/compile_commands.json` on its own, `--limit <seconds>` each (`--jobs` at once, `--match <substring>` for some of them), kills one that passes the limit with its children, and names those apart from the compiles that failed. The preset is built first (or has got as far as the stuck source): the commands read its precompiled headers, and a header changed since then fails the compile. Outputs go to a temporary folder. Exit codes: 0 ok, 1 a source over the limit, a failed compile or a missing precompiled header, 2 a bad argument or no matching source, 77 no `compile_commands.json`.

`repro/llvm21_unswitch_hang.cpp` is the compiler's blow-up that made one engine source hang at `-O3`, alone in a file for an LLVM issue (its header has the command); no build compiles it.

## Emulator

Once per machine (arm64 image on Apple silicon): `sdkmanager "emulator" "system-images;android-36;google_apis;arm64-v8a"`, `avdmanager create avd -n bagi-arm64 -k "system-images;android-36;google_apis;arm64-v8a" -d pixel_7`. Start it without a window: `emulator -avd bagi-arm64 -no-window -no-audio -no-boot-anim -gpu swiftshader_indirect -no-snapshot` (in the background; `adb shell getprop sys.boot_completed` is `1` when it is up, about 40 s). The first start of an app shows Android's "Viewing full screen" hint over the game until it is dismissed.

**An update check:** pack with `build --debuggable`, `run` the APK, change something in the content, pack again and `adb -s emulator-5554 install -r` it, `run` it, then `adb -s emulator-5554 shell run-as <package> ls files/bagi-unpacked/...` shows the change. A phone is usually on `adb devices` too: give every `adb` the emulator's `-s` and `run`/`pull` its `--device`.

## Tests

`.venv/bin/python -m pytest tools/mobile/tests`: the bundle (layers, the overlay order, the skip rules of the desktop export, the index and its stamp), the manifest, the log judge and the lifecycle verdict, the key's passwords, the presets and the NDK search of the toolchain file (`cmake -P` on a fake SDK). `test_apk_target.py`: the secrets, the version code, the main checkout of a worktree, the publish refusals, `--publish-file` (the same bytes and no build, the started, the awaited and the old red test run, the `published:` line), the build's run in the background (detached, none with a result, a run going or a `todo/` branch), the suite `apk` (the declaring presets, the gate over a real results file, the three paths, a repository without it). `test_compile_limit.py`: the verdicts of `compile_limit.py` on commands that are Python one-liners. Nothing needs the SDK or a device; a run on the emulator is by hand, not a ctest.
