Whether this editor has File, New app... is the row `project.new`: read `editor_commands(id="project.new")` and its `available` before you name a menu item to the person, and when it is not available say so and do not look for another way to make a project.

## Make or open a project
<!-- keywords: new app, new project, open project, make a project, switch project -->

Only where `editor_commands(id="project.new")` says `available`. Make one: `editor_command(id="project.new")`, then `editor_panel_set(id="NewAppPanel", bind="newApp.name", value="<name>")`, `editor_panel_set(id="NewAppPanel", bind="newApp.folder", value="<folder>")` (a full path) and `editor_panel_set(id="NewAppPanel", bind="newApp.templateIndex", value="<template>")` (the template's name), then `editor_command(id="project.new.create", argument=...)`: `here` opens it in place of this editor, `only` just makes it. Open one with `editor_command(id="project.open", argument="/full/path")`, which also replaces this editor. Unsaved edits are `unsaved_changes`: save first. An answer with `closing` means the editor is restarting: wait a few seconds, then call `status`. Without it nothing was opened: `editor_panels(id="NewAppPanel")` says why in `newApp.error` or `newApp.openError`, and `project.open.close` closes that popup.

## Quit and restart
<!-- keywords: quit, restart, close the editor, reconnect, discard, mode.toggle -->

`editor_command(id="file.quit")` ends the editor and `file.restart` starts it again on the same port and token; `mode.toggle` goes to the Play run mode and back. They, and opening a project, are `unsaved_changes` over unsaved edits: save first, or pass `discard: true` when the person said the edits may go. The answer says in `closing` what ends and in `reconnect` how to reach an editor again.

## Export an Android app
<!-- keywords: android, apk, export, phone, signing key, versionCode, install -->

Only where `editor_commands(id="export.start")` says `available` (else tell the person what `unavailable` says), with a project open; save your edits first. The downloaded Mac editor needs no SDK, JDK or Python. The settings ("An Android app" above) are optional files of the project, written with your own file tool if you have one; raise `versionCode` in `android/app.json` for each update.

1. `editor_panels()`: if `ExportPanel` is not `open`, `editor_command(id="view.export")` (on an open one it closes it).
2. Tick the box of Android alone: `editor_panel_set(id="ExportPanel", bind="export.android", value=true)` and `editor_panel_set(id="ExportPanel", bind="export.desktop", value=false)`; where the panel shows the box of the web page, `editor_panel_set(id="ExportPanel", bind="export.web", value=false)`.
3. The person's tick **Upload to builds** is remembered, and a run with it on sends the APK. Read `export.upload` in `editor_panels(id="ExportPanel")`: where it is shown and `true` and they did not ask to upload, `editor_panel_set(id="ExportPanel", bind="export.upload", value=false)`, and set it to `true` again once the job of the next step ended.
4. `editor_command(id="export.start")`, then `job_status(id, wait=30)` with its `job` until it ends; `<Name>.apk` is in `result.folder`. No `job`: `editor_panels(id="ExportPanel")` says why in `export.status`.

To try it on a phone or an emulator that is connected to this computer, follow "Run an APK on a phone or an emulator". Else tell the person to copy the APK to the phone and open it there, and to keep a copy of the signing key's folder `BagiEngine/android-signing` (on a Mac in `~/Library/Application Support/`): without it no update of their apps installs.

## Run an APK on a phone or an emulator
<!-- keywords: run on device, adb, emulator, phone, frame time, fps, device_screenshot, export.runOnDevice -->

Only where `editor_commands(id="export.runOnDevice")` says `available` (else tell the person what `unavailable` says: the computer needs Android's `platform-tools`, nothing else). The APK is the one of the window's last export, so make it first ("Export an Android app"), with the box of Android ticked.

1. `editor_panels()`: if `ExportPanel` is not `open`, `editor_command(id="view.export")`.
2. `editor_command(id="export.listDevices")`, then `editor_panels(id="ExportPanel", bind="export.devices")`: a row with `canRun` true is ready; `state` says what the person has to do for another one, `export.deviceNote` why none can run.
3. `editor_command(id="export.runOnDevice", argument="<serial>")`; without `argument` the only ready device. It installs over the app there and never uninstalls, so saves are kept. No `job`: `export.status` says why.
4. `job_status(id, wait=30)` until it ends; `result.device` has the frame times, draw calls, triangles and the log's errors and warnings. An emulator's numbers carry a `note`: they say nothing of a phone.
5. `device_screenshot()` shows the screen.

## Export several packages and upload them to builds
<!-- keywords: upload, builds, bagi-ci, export.upload, share, send, several targets, stale -->

Sending needs a project open and `editor_commands(id="export.upload")` `available` (else say what `unavailable` says). You can send, not share. Upload only when the person asked. Their tick `export.upload` is remembered and a run with it sends: read it in `editor_panels(id="ExportPanel")` before `export.start`.

1. Open the panel and save, as above. Set `export.desktop`, `export.web`, `export.android` (the targets) and `export.upload` with `editor_panel_set`.
2. `editor_command(id="export.start")`, then `job_status(id, wait=30)` until it ends. `result.targets` has each `folder` and `upload` (`sent`, `already`, `failed`); `result.page` lists the builds. Then set `export.upload` back with `editor_panel_set` to what it was before step 1, or the person's next export does what they did not choose.
3. To send a package already made: `editor_command(id="export.upload")`, `argument` `Desktop`, `Web` or `Android` for one; it answers its own `job`.

No `job` and `export.staleUpload` not empty: the project was saved after the package was made. Export again; only if the person wants the old package, `editor_command(id="export.uploadAnyway")`.

