# The engine puts the NDK's licence texts into every APK's notices

- Version: 0.46.4
- Entry: engine-apk-ndk-notices
- Date: 2026-12-11
- Bump: patch

## Added
- `tools/mobile/android_notices.py`: `append` adds the NDK's licence texts (LLVM runtime, bionic crt objects; cpufeatures in Debug) to an Android notices file, `verify` checks an APK carries them.

## Changed
- `be_add_third_party_notices` on Android appends the NDK's licence texts to the game's `THIRD_PARTY_NOTICES.txt` after the bundler's step; a missing text or an empty `ANDROID_NDK_ROOT` fails the build. Adapt: a game that appended the texts itself (Mahjong's `tools/android_notices.py` and its POST_BUILD step) drops its own step.
- `apk_target.py` verifies the APK's notices after a build and before a `--publish-file` gate or upload, and refuses an APK without the texts. Adapt: drop a pipeline's own `verify` step of the APK.
