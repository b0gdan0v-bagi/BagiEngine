# tools/mobile — APKs and runs on a phone

`android_apk.py` (standard library only) packs the APK of a game from an `android-*` build and runs it on a device or an emulator. The build side, the bundle and the overlay are in `mobile/CLAUDE.md`.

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

## A source the compiler does not finish

```bash
python3 tools/mobile/compile_limit.py --build build/android-release      # in a game: engine/tools/mobile/compile_limit.py
```

Run it after a new NDK, after a change of the Release flags and when an Android build seems stuck. It compiles every source of `<build>/compile_commands.json` on its own, `--limit <seconds>` each (`--jobs` at once, `--match <substring>` for some of them), kills one that passes the limit with its children, and names those apart from the compiles that failed. The preset is built first (or has got as far as the stuck source): the commands read its precompiled headers, and a header changed since then fails the compile. Outputs go to a temporary folder. Exit codes: 0 ok, 1 a source over the limit, a failed compile or a missing precompiled header, 2 a bad argument or no matching source, 77 no `compile_commands.json`.

`repro/llvm21_unswitch_hang.cpp` is the compiler's blow-up that made one engine source hang at `-O3`, alone in a file for an LLVM issue (its header has the command); no build compiles it.

## Emulator

Once per machine (arm64 image on Apple silicon): `sdkmanager "emulator" "system-images;android-36;google_apis;arm64-v8a"`, `avdmanager create avd -n bagi-arm64 -k "system-images;android-36;google_apis;arm64-v8a" -d pixel_7`. Start it without a window: `emulator -avd bagi-arm64 -no-window -no-audio -no-boot-anim -gpu swiftshader_indirect -no-snapshot` (in the background; `adb shell getprop sys.boot_completed` is `1` when it is up, about 40 s). The first start of an app shows Android's "Viewing full screen" hint over the game until it is dismissed.

## Tests

`.venv/bin/python -m pytest tools/mobile/tests`: the bundle (layers, the overlay order, the skip rules of the desktop export, the index and its stamp), the manifest, the log judge and the lifecycle verdict, the key's passwords, the presets and the NDK search of the toolchain file (`cmake -P` on a fake SDK), and the verdicts of `compile_limit.py` on commands that are Python one-liners. Nothing needs the SDK or a device; a run on the emulator is by hand, not a ctest.
