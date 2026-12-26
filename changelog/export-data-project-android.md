# Export: an Android app of a project without C++

- Version: 1.63.0
- Entry: export-data-project-android
- Date: 2026-12-26
- Bump: minor

## Added
- The Export window and `export.start` make a signed APK of a project of data and scripts, with no Android SDK and no JDK on the machine.
- `tools/export/export.py build --project <folder> --platform android` does the same from a checkout, from a ready player or with the SDK, the NDK and a JDK.
- One signing key per person is made at the first export, in `BagiEngine/android-signing` of the person's data. Keep a copy: without it no installed app can be updated.
- The export warns of the actions and axes that a touch screen cannot give.

## Changed
- An APK packed without `--orientation` whose window is portrait or resizable stays landscape, where it used to follow the phone. Pass `--orientation all` to keep the old behaviour.
- The pipeline `editor` needs the Android SDK, the NDK and a JDK on its machine, and the editor's package grows by the Android player.
