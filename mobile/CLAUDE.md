# mobile/ — a game on a phone

What the engine adds for a phone build: the settings overlay `config/` and the Android side `android/`. Android only for now; iOS and the app lifecycle beyond SDL's own are the rest of the todo entry `mobile-platforms`.

## Android

**Build.** The presets `android-debug` / `android-release` (`CMakePresets.json`, hidden base `android`: arm64-v8a, API 26 and up, `c++_static`, no tests, no editor) cross-compile with the NDK that `cmake/android/BagiAndroidToolchain.cmake` finds: `ANDROID_NDK_ROOT` or `ANDROID_NDK_HOME`, else the newest `ndk/<version>` of the SDK (`ANDROID_HOME`, `ANDROID_SDK_ROOT`, then `~/Library/Android/sdk` on macOS). No preset names a machine path, so a game that includes the engine's presets gets them too. `BagiPlatformOptions.cmake` sets `ENGINE_TARGET_ANDROID` / `ENGINE_TARGET_MOBILE` and `PLATFORM_ANDROID`, and forces Vulkan, the control server (with the room server) and the tests off; SDL stays shared, since SDL's Java activity loads `libSDL3.so` by name and its JNI entry points live there. The vendored fmt is compiled as C++17 under the NDK's Clang 21 (`BagiEngine.cmake`, the rule of the web). A Release build is `-O2`, not the NDK's `-O3`: Clang 21 at `-O3` did not finish one engine source in 50 minutes (`BagiPlatformOptions.cmake`).

**The game is a library.** `be_add_game_executable` makes `lib<Name>.so` (`cmake/BagiAndroid.cmake`): `src/main.cpp` includes `<SDL3/SDL_main.h>` there, so `main` becomes the `SDL_main` the activity calls. No checkout path is compiled in, no `<Name>Cook` target and no export manifest; `<build>/android/<Name>.json` describes the libraries, the content roots and the notices for the packer.

**The APK** is packed by `tools/mobile/android_apk.py build` (`tools/mobile/CLAUDE.md`) with the SDK's build tools, no Gradle: SDL's Java sources (`external/SDL/android-project`) plus `android/java/dev/bagi/engine/BagiActivity.java`, which names the game's library from the manifest's `dev.bagi.library` (`android/AndroidManifest.xml.in`), SDL's template resources with the game's label, the libraries stored uncompressed and aligned to 16 KB pages (`extractNativeLibs="false"`), signed with the debug key unless a key is named. The libraries are stripped unless `--keep-symbols` (a debug engine library is over 100 MB).

**Content on the phone.** Android lets an app open a file of its APK but not list a folder or ask a size (SDL 3.2), and the engine lists and stats its content. So the content travels as a **bundle** in `assets/bagi/` (a package layout: `bagi-package.txt`, `content/engine`, `content/game`, `content/platform`, and the index `bagi-files.txt`: a stamp of the content, then every file), and `src/main.cpp` unpacks it into the app's internal storage before anything reads it (`BECore/FileSystem/BundledContent.h`; once per build: the same index there means the copy is current; another removes the old copy first and writes the index last, so a cut unpack is done again). The roots are then the unpacked `content/engine`, `content/game` and `content/platform`. The storage folder is also the working directory, so a relative write (`engine.log`, `imgui.ini`) lands in the app's own folder. A failure there is logged through `SDL_Log` (the loggers are not up) and ends the start.

**Logs** go to logcat: `OutputSink` writes there on Android (`adb logcat -s Bagi`), at the priority of the level.

**Lifecycle, as SDL gives it** (checked on the emulator): Home pauses the loop inside SDL (its `SDL_HINT_ANDROID_BLOCK_ON_PAUSE` default) and keeps the GL context; the return draws the same state. The first frame after a long pause is one frame of `Time::kMaxFrameTime`. Back is a key (`SDLK_AC_BACK`) nothing handles. Not yet in the engine: an event to save in before the background, low memory, a lost GL context, Back, vibration (the entry `mobile-platforms`).

## config/ — the platform overlay

`ApplicationConfig.xml` (SDL renderer, Game mode, `fileWatch="Off"`), `SDLWindowConfig.xml` (full screen, high pixel density) and `LoggerConfig.xml` (logcat, a file log in the app storage). The packer puts them in `content/platform/config`, on top of the game, with the game's own `mobile/config/` files of the same name over the engine's: a game that wants its clear colour ships `mobile/config/ApplicationConfig.xml`. The layer replaces whole files, as every layer does (`FileSystem/CLAUDE.md`).

## What the owner provides

The Android SDK with `platform-tools`, a `build-tools` and a `platforms;android-<n>`, an NDK (`sdkmanager "ndk;<version>"`), a JDK (Android Studio's is found on macOS); for a check without a phone the `emulator` and an arm64 system image (`tools/mobile/CLAUDE.md`, "Emulator"). A release key per game stays out of git (the todo entry `android-apk-targets`).
