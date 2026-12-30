# Export/Device

A run of an exported APK on a connected Android device or emulator, by the editor itself (no ImGui): the downloaded editor has no Python, so what `tools/mobile/android_apk.py run` does is done here with `adb`. The one thing of the machine it needs is Android's `platform-tools`.

## `adb`

- `GetExportAdb` looks once a run of the editor (`ReadExportAdbSources`): `BAGI_ADB` (set: that file or nothing, so a person with an unusual SDK names theirs and a check takes `adb` away), `ANDROID_HOME`, `ANDROID_SDK_ROOT`, the SDK folder of the OS, the `PATH`.
- **No test runs the real one:** `SetExportAdb` replaces the lookup and `BagiEngineTests` sets none for the whole program; a listing and a run take the runner of the tools, so a test answers for `adb`.
- A device is one `adb devices -l` names. One that cannot be run on (`unauthorized`, `offline`) is listed with what the person has to do (`ExportAdbStateAdvice`), and a listing never answers an empty list without its reason.

## A run

`RunExportDevice` (`ExportDeviceRun.{h,cpp}`) blocks; `IExportLauncher::StartDeviceRun` and `StartDeviceList` put it and the listing on a thread of their own, cancelled and joined as a package's export is. It follows `run_on_device` of `android_apk.py`, so a change of how an APK is started or judged is looked at in both.

- **The device** is one of `adb devices`: the named one, else the only ready one. None of several is guessed.
- **Never `uninstall`,** whatever an install says: what the app saved lives in it. A refused install is quoted with what the person can do.
- **`adb shell` joins its arguments for a shell of the device,** so only a checked package name, numbers and constants go there. A serial or a path is an argument of `adb` itself.
- **The report** comes from any APK by the integer extra `dev.bagi.frameReport` (`BagiActivity`). An APK of an older engine logs none, which the message of the time limit says.
- **The log is cleared first** and a clear that fails fails the run: the report of an earlier run would be read as this one's. Each look asks for the process before it reads the log, so all a dead process wrote is there.
- **What fails a run:** a crash of this package (Java or native), a library that did not load, a start-up failure of `src/main.cpp` (logged under the tag `SDL/APP`), the process gone, no report in time, a report that cannot be read. Error lines of the engine alone do not fail a run that reported. A device logs every app, so by process id another app's crash (Java by its `Process:` line, native by the `>>> name <<<` of its tombstone) is left out, and so is a `linker` line of a process not known as the app's (`pidof`, the `Bagi` lines, its `Process:` line); with none known the line is kept, since it cannot be told.
- **Limits:** an install, a log and a picture are each given far more than a tool is by default; an app can fill a log with an error a frame.
- The picture is taken whenever the app was started and nothing cancelled the run, also after a failure. A run removes the picture of the one before it first, and nothing stops the app at the end: the person looks at it.
- The first `adb` call of a machine starts its server, which stays; `RunTool` does not wait for it.

## The result

One line of JSON in `GetReport()`, on a failure and a cancel too: `{serial?, model?, emulator?, package, note?, frames?, fps?, cpuMs?, gpuMs?, gpuNote?, frameMs?, drawCalls?, triangles?, errors, warnings, errorCount, warningCount, screenshot?, error?}`. The times, draw calls and triangles are `{p50, p95}`; `gpuMs` is null with `gpuNote` where the renderer of the device gives no GPU time, and `note` marks an emulator, whose numbers say nothing of a phone. `errors` and `warnings` are the first lines of each, the counts are of all. A list's line is `{devices: [{serial, model, state, emulator}], error?}` (`ParseExportDeviceList`).

## The window

`ExportDevice` (`ExportDevice.{h,cpp}`) is what `ExportPanelModel` holds of this folder.

- **The APK** is that of the last export, as for `export.upload`. Its package and file name come from the project's settings read when the Android target started, not out of the APK: only the settings are read, so a project whose app the package refuses still runs what the script exported.
- **A run** is the window's one operation (job kind `export`, `result.device`, its lines in `export-device.log`); **the list** is a process beside it, so it never holds up an export. The list is read when the window opens, after an APK export and on `export.listDevices`, never on a timer.
- Without `adb`, `export.listDevices` and `export.runOnDevice` are not offered (`EditorHost.cpp`).
- The picture (`export-device.png`) is beside the log; only a report that names it makes `export.openScreenshot` show it.
- **`device_screenshot`** (`ExportDeviceControl.{h,cpp}`, registered by the window's model) answers the last run's picture from that file; a run that goes has none yet.
