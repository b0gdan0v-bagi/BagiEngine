# Android builds: a game as lib<Game>.so, its content bundled in the APK, android_apk.py

- Version: 0.31.6
- Entry: mobile-platforms
- Date: 2026-11-28
- Bump: patch

## Added
- Presets `android-debug` / `android-release` (arm64-v8a, API 26, `c++_static`) with `cmake/android/BagiAndroidToolchain.cmake`, which finds the NDK from `ANDROID_NDK_ROOT`, `ANDROID_NDK_HOME` or the SDK's newest `ndk/<version>`; `ENGINE_TARGET_ANDROID`, `ENGINE_TARGET_MOBILE` and the define `PLATFORM_ANDROID`. Adapt: nothing; a game that includes the engine's presets gets them.
- On Android `be_add_game_executable` makes `lib<Name>.so` and writes `<build>/android/<Name>.json` for the packer (no Cook target, no export manifest). Adapt: nothing.
- `tools/mobile/android_apk.py build|run`: packs a signed APK without Gradle (the content as a bundle in `assets/bagi/`) and runs it on a device or emulator. Adapt: a game that wants its own phone settings ships `mobile/config/<File>.xml`.
- `BECore/FileSystem/BundledContent.h`: `ParseBundleIndex`, `UnpackBundle`, `MobileAppStorage`; `PackagedContentRoots::platform` (the `content/platform` layer, set when the folder exists). Adapt: nothing.

## Changed
- `OutputSink` writes to logcat on Android. A Release build for Android is `-O2` (entry `android-o3-exprchecker-hang`). Adapt: nothing.
