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
2. Tick the box of Android alone: `editor_panel_set(id="ExportPanel", bind="export.android", value=true)` and `editor_panel_set(id="ExportPanel", bind="export.desktop", value=false)`.
3. `editor_command(id="export.start")`, then `job_status(id, wait=30)` with its `job` until it ends; `<Name>.apk` is in `result.folder`. No `job`: `editor_panels(id="ExportPanel")` says why in `export.status`.

Tell the person to copy the APK to the phone and open it there, and to keep a copy of the signing key's folder `BagiEngine/android-signing` (on a Mac in `~/Library/Application Support/`): without it no update of their apps installs.
