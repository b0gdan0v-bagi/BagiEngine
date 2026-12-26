# Export/Device

A run of an exported APK on a connected Android device or emulator, by the editor itself (no ImGui): the downloaded editor has no Python, so what `tools/mobile/android_apk.py run` does is done here with `adb`. The one thing of the machine it needs is Android's `platform-tools`.

## `adb`

- `GetExportAdb` looks once a run of the editor (`ReadExportAdbSources`): `BAGI_ADB` (set: that file or nothing, so a person with an unusual SDK names theirs and a check takes `adb` away), `ANDROID_HOME`, `ANDROID_SDK_ROOT`, the SDK folder of the OS, the `PATH`.
- **No test runs the real one:** `SetExportAdb` replaces the lookup and `BagiEngineTests` sets none for the whole program; a listing and a run take the runner of the tools, so a test answers for `adb`.
- A device is one `adb devices -l` names. One that cannot be run on (`unauthorized`, `offline`) is listed with what the person has to do (`ExportAdbStateAdvice`), and a listing never answers an empty list without its reason.
