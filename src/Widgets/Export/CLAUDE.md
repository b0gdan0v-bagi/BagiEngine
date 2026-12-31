# Export

The editor's side of the export: desktop, web and Android. The work (build, package, cancel of the build, serving a web package) is `tools/export/export.py`; the editor starts it, reads its output and shows it. Only a package of the editor that has no script does a part of it itself. Read `tools/export/CLAUDE.md` first: the command line, the output lines and the exit codes are written twice, there and here. Editor only (`.claude/rules/widgets-module.md`).

| File | What |
|------|------|
| `ExportLaunch.{h,cpp}` | the argument lists, the path of the running program, `IExportProcess` / `IExportLauncher` and their implementation (SDL processes, the thread of a package's export, its page server) |
| `ExportLog.{h,cpp}` | the output as classified lines, read from the log file; no ImGui |
| `ExportScenes.{h,cpp}` | the scene names of the app's content; no ImGui |
| `ExportProject.{h,cpp}` | what makes a project folder into an app: the name, the bundle id, the refusals, the files a package takes (`tools/export/CLAUDE.md`, "A project's app"); no ImGui |
| `ExportApp.{h,cpp}` | the export a macOS package of the editor makes by itself ("The export without the script"); no ImGui |
| `ExportOutput.{h,cpp}` | what every export of a package shares: the rules of the output folder, the swap of `.partial` for it, the run's lines and tools, the config a player plays; no ImGui |
| `ExportStreamed.{h,cpp}` | what a project's web page publishes beside itself: the files of its `streamed/` folders, their index and the refusal of a scene that names one; no ImGui |
| `ExportWebApp.{h,cpp}` | the project's `web/app.json`, and the web app manifest and icons of its page; no ImGui |
| `ExportWeb.{h,cpp}` | the web page a package of the editor makes of a project from the player it carries ("The export without the script"); no ImGui |
| `ExportAndroid.{h,cpp}` | the APK a package of the editor makes of a project from the ready Android player it carries ("The APK"); no ImGui |
| `ExportAndroidProject.{h,cpp}` | what a project says about its APK: `android/app.json`, `android/icon.png` and the Android section of `permissions.json` (`android_project.py`, `app_permissions.py`); no ImGui |
| `ExportAndroidManifest.{h,cpp}` | the binary manifest of the ready Android player, read, written and rewritten for a project, byte for byte as `android_manifest.py`; no ImGui |
| `ExportApkFile.{h,cpp}` | an APK written, aligned and signed (Signature Scheme v2) as `apk_file.py` does (`tools/export/android/CLAUDE.md`, "An APK written by the export's own code"); no ImGui |
| `ExportTouch.{h,cpp}` | the actions and axes of a project a touch screen cannot give (`touch_controls.py`); no ImGui |
| `ExportSigningKey.{h,cpp}` | the person's key for APKs, found, made and signed with in the files of `android_signing.py` and `rsa_key.py` (`tools/export/android/CLAUDE.md`, "The signing key"); no ImGui |
| `Upload/` | a send of export folders to the person's artifacts by `bagi-ci` (`Upload/CLAUDE.md`); no ImGui |
| `Device/` | a run of an APK on a device or an emulator by `adb` (`Device/CLAUDE.md`); no ImGui |
| `ExportJobKind.{h,cpp}` | the job kind `export`: an agent's view of the run (below) |
| `ExportPanelModel.{h,cpp}`, `ExportPanel{Upload,Device}.cpp` | the model of the Export window and its reflected view; no ImGui |
| `ExportSlots.{h,cpp}` | the slot `exportOutput`, the output list: the one part that draws with ImGui |

## Three kinds of export

| The editor | A project open | What is exported |
|------------|----------------|------------------|
| run from a build | no | the running program, by the script (`--exe`), desktop or web |
| run from a build | yes (`FileSystem::GetProjectFolder`) | by the script, every scene: the project as an app of its own (`--project --app --play`), its web page (`--project --platform web`, `tools/export/web/CLAUDE.md`) or its APK (`--project --platform android`, `tools/export/android/CLAUDE.md`) |
| a package that can export (`GetExportPackage`) | yes | the project as an app of its own, by `ExportApp`; its web page, by `ExportWeb`, or its APK, by `ExportAndroid`, when the package carries that player |
| such a package | no | nothing: the export fails and asks to open a project |

- **A package can export** when it is a macOS bundle of the editor whose program is `BagiPlayer`, the one program that takes its name and start scene from a `project.xml`. The Windows editor and an app's own editor do not, so their Export is unavailable (`EditorHost.cpp`), with the reason in the Build menu and in `editor_commands`.
- The script is found among the program's roots, never in the open project (`FindProgramScript`), and run by the Python of `BECore/Utils/EngineTools.h`, which the Generate panel's bridge shares. What it gets as `--exe` is `argv[0]` (`CommandLine::GetProgramPath`) made absolute: an editor started by a bare name from `PATH` cannot export without a project.

## The export without the script

A package makes a project folder into its macOS app (`ExportApp`), its web page (`ExportWeb`) or its APK (`ExportAndroid`), as `ExportAppRequest::platform` says, out of its own files, for a machine with no compiler and no Python. The plan (`PlanExportApp`, `PlanExportWeb`, `PlanExportAndroid`; main thread) finds everything that can be refused and writes nothing; the run only reads and writes files and runs `chmod`, `codesign` and `ditto`, so a worker thread may do it.

### The app

- **From the package** (its folder is `Contents/Resources`): every file of `Contents/MacOS`, the program renamed; `content/engine` whole, with the cooked shaders (nothing here compiles one, hence the refusal of a project's own shaders); the renderers of `content/platform`'s `ApplicationConfig.xml`; the notices and the icon. The editor's own `content/app` and the rest of its platform folder stay out. The zip is named after the processor the editor is built for (`kExportProcessor`): an `arm64` app does not run on an Intel Mac, an `x86_64` one runs on Apple silicon under Rosetta. The program is the editor's, so the marker switches Ctrl+Shift+E and Ctrl+Shift+P off; the script's release apps are built without an editor, so it writes no such line.
- **Shared with the script, and changed together with it:** the naming and refusals (`ExportProject`, `data_project.py`); the bundle's layout, `Info.plist` and the config rewrite (`package_app.py`); the rules of the output folder and its `.partial` / `.previous` (`package_desktop.py`); the lines and exit codes ("Output").
- **Where it differs:** no migration (the editor migrated the project when it opened it) and no cook, so the app ships the project's configs as XML, not cooked (a release app of the script ships them cooked); the bundle is signed ad hoc and a signing that fails is only a warning, `CFBundleVersion` is 1, and of `permissions.json` only `apple.usage` is taken.
- Files are copied by the engine, not by a tool, so the app does not inherit the editor's quarantine attribute.

### The web page

- **From the package:** `web-player/` (`tools/export/web/CLAUDE.md`, "The player the editor carries"): its page is copied whole and filled with the pack, `streamed/`, the name, the icons and `manifest.json`. A package without all of it has no web export (`FindExportWebPlayer`).
- **Shared with the script, and changed together with it** (`web_project.py`): what the pack holds and leaves out, the config rewrite, the title, `manifest.json`, the marker and what the zip holds.
- **Where it differs:** no migration and no cook, so a project with shaders of its own is refused (a build of the engine exports it); `index.html` gets no compressed copies, so those of the player are removed.
- The page is put together in a folder below `.partial` and zipped alone, then moved up beside the marker: the zip then holds `index.html` at its root and neither the marker nor itself.

### The APK

- **From the package:** `android-player/` (`tools/export/android/CLAUDE.md`, "The ready player"): the APK's parts, the engine's content, its cooked shaders and the phone's settings (`FindExportAndroidPlayer`: of this engine version and whole). No SDK, no JDK and no tool of the system runs. The signing key is the person's, the same files the script uses (`ExportSigningKey`).
- **Shared with the script, and changed together with it** (`android_project.py`, `android_apk.py`): the settings, the rewritten manifest, the icons, the content bundle with its index and stamp (`tests/android_bundle_cases.json` of `tools/export/` holds both), the APK's bytes, the warning about touch, the marker and the lines.
- **Where it differs:** no migration and no cook (a project with shaders of its own is refused), no second check of the notices, version code 1 unless `android/app.json` says one, the steps are `bundle`, `key` and `package`, and the content is read from the project itself, where the script reads a staged copy.
- The plan rewrites the manifest, since only that sees a permission the player declares itself.

### Running

- **Thread.** `StartPackageExport` plans on the main thread, so a refusal is a failed start, and runs the export on a thread of its own. Destroying the process cancels and joins it: a detached thread could outlive the services it uses. A cancel kills the running tool (`ToolRunLimits::cancel`), so neither waits for one. The tools have a far longer limit than `RunTool`'s own, since `ditto` and `codesign` take as long as the project is large.
- `export.run` of its result starts the app with `open -n`; the app's name is read from the marker of the result folder.

## The rules of a web page written twice

`ExportWeb` follows `tools/export/web_project.py`; of its parts, `ExportStreamed` follows `tools/web/streamed_split.py` as that script runs it on a project, `ExportWebApp` follows `read_app_file` / `write_web_app` of `tools/web/package.py`. **`tools/export/tests/web_page_cases.json` holds both sides to the same output**: a change of either rule adds or changes a case there.

- The index is the script's byte for byte (order, Python's escaping and URL quoting); the refusal sentences are the script's. The web manifest is the same JSON, not the same text, and a generated icon the same picture, not the same file.
- The names a scene and its node files bring are read from the parsed XML, where the script matches patterns in the text, and from the project itself, where the script reads a staged copy. A node file that does not parse stops an export only when the scene loads it.

## Process

- **Output goes to a file, not a pipe**: nobody need read while the panel is closed, and a full pipe would stop the build. Both streams share the handle, so their lines stay in order.
- **Cancel** writes `cancel` to the script's input and closes it; the script then stops the whole build. The script is killed only after `kExportKillGraceMs`, longer than the grace it gives the build, and only from `Poll`. Destroying a running process of the script cancels it and does not wait, so a mode switch never blocks.
- Not an SDL background process: that one has no exit code.

## Log

- `ExportLog` follows the file from its start and opens it at the first read after the process was started. Lines are classified by the marks CMake, the compilers, ninja and the script write; the counts include the lines no longer kept.
- A read that finds nothing allocates nothing; the revision moves only with the lines.
- **Windows:** SDL opens a file for writing with no sharing and for reading only without a writer (`BECore/File/CLAUDE.md`, "Traps"), so the log is expected to open only after the export ended: the lines arrive at the end. Not run there.

## Model

- One run at a time: `export.start` does nothing while one runs. A run makes the ticked and offered targets one after another (`kTargets`: a new platform is one row, one view field and one check box). A target that fails or is refused does not stop the rest; a cancel stops the one that runs and drops the rest. The exit code decides the state of a target; a cancelled script that was killed has none of its own and counts as cancelled. The run succeeds only when every target did, and a result stays usable beside a failure or a cancel.
- With "Upload to artifacts" ticked, a last phase of the run sends what succeeded (`Upload/CLAUDE.md`).
- With several targets and a named output folder each goes into `<folder>/desktop`, `web` or `android`, since an export replaces its folder whole.
- **Lifetime.** The model owns the process. Closing the window keeps the export running: the progress source of the status bar (`PollProgress`; `src/Widgets/Feedback/CLAUDE.md`), else the next `Update`, takes its end and the rest of the log; destroying the model, which a switch to Play mode does, cancels it.
- **The log** is `export.log` in the editor's user folder, removed and made again for each target (it holds the last one only; the window keeps the lines of the whole run), so a cancelled export that is still ending writes on into its own file. Two editors share the name.
- `export.run` of a desktop result starts the package (through the script, or `open` for one the editor made) and does not follow it: only a program that cannot be started is reported. It and `export.openFolder` take the platform of one package of the last run, else the first that can, whatever is ticked now.
- An unsaved editor document shows a line and does not block the export, which reads the saved files. Documents are asked and the scenes listed when the window opens, when the pointer comes back to it and at a start, not each frame (both allocate).

## Job

`ExportJobKind` (a member of the model, registered in `Initialize()` with `CoreManager::GetControlService()` or the service `SetControlService` names; `.claude/rules/control-jobs-api.md`) is what `job_status` reads. The operation serial moves once a run, at the first process `Launch` makes (and once for a send of its own, `Upload/CLAUDE.md`), so an `export.start` that was refused (a run is going, the export cannot start) is no operation and gets no job. Every read first takes the end and the new output of the process, so the job is true while the window is closed; its lines are the log's by absolute number (`GetDroppedCount() + index`), its cancel is the button's `Cancel()`, its result is `{errors, folder, page?, targets: [{platform, state, folder?, error?, upload?, uploadError?}], warnings}`, on a failed and a cancelled job too (`folder` is the first success, absent without one). The model's end ends the job `cancelled`.

## The server of a web result

- `export.run` of a web result starts a server through the launcher, with a log of its own (`export-serve.log` beside the export's); one at a time. From a build it is `serve` of the script, followed by `Start`: the script opens the browser, so it opens on Windows too, where the log is read late.
- A package has no script: `StartPageServer` runs `PageServer` (`src/Modules/RemoteControl/CLAUDE.md`, "The page server") in the editor and writes the script's lines, and the model opens the address. A run whose window is unattended opens nothing (a test or an agent must not put a browser on the person's screen): `serveUrl` tells it. A build without the sockets offers no Web in a package.
- It lives until `export.stop`, a new export (which replaces the folder it serves) or the end of the model. Closing the window leaves it. A stop cancels and keeps the process, polled until it ends: the kill after the grace works only through `Poll`.
- A server that ends by itself is a problem line with the script's reason.

## Scenes and the check

- **Scenes** are listed from the file the script cuts (`tools/export/CLAUDE.md`, "Scenes left out"), so the same rule is written twice. The first one and every scene a registered app's `GetSceneName()` names (an empty name names none) are locked: the app opens on them. A scene the app switches to by another name is not known.
- The choice is kept by name and a new scene is exported. A list that cannot be read exports every scene and says so; the choice waits for the next list.
- **The check** is `CheckContentAssets` (`src/Widgets/AssetBrowser/CLAUDE.md`, "The content check"), on `export.check` and at each start. It reads every source on the main thread and never stops an export: its lists can miss a name built in code. Scenes left out are checked too, since their assets ship all the same.

## Window

`config/panels/ExportPanel.xml` over `ExportPanelModel`: the floating window `Export###Export`, hidden at start (Build > Export, `view.export`): the targets and configuration, the sections Scenes, Assets (the check) and Device, the actions, the status and the output. Scenes are hidden for a project and the configuration in a package. The box of a target that cannot be made is hidden (`offersWeb`, `offersAndroid`) and a hidden one is skipped; when Desktop is alone the row is hidden (`offersPlatform`) and Desktop is ticked. An APK result has no Run (`offersRun`): the section Device runs it (`Device/CLAUDE.md`, "The window"), and the status says how it reaches a phone without one. After a run of several targets the table `results` lists each with its own Open folder, Run and Upload, in place of the first two of the actions row. The status is one text per `statusStyle`, because a text's style is a literal of the asset. The output list takes the height the elements above it leave, follows the end unless the user scrolled up, and a right click on a line copies it; the server's output is not listed. Its slot is what tells the model that the pointer is over the panel. Not covered by a test or a shot scene: the colours and the layout, the following of the end, a long real build, Open folder, Run on a real package and the script's real server.

## Tests

`ExportLaunchTest` (arguments, the program's path, a stand-in Python script for the streams, the cancel, the destroy and the kill, the package's page server over a real socket), `ExportLogTest` (classification, partial lines, the bound, the result lines), `ExportScenesTest` (which file gives the scenes), `ExportProjectTest` (a project folder: the names shared with the script and the refusals), `ExportStreamedTest` and `ExportWebAppTest` (the shared cases of a web page), `ExportAndroidProjectTest`, `ExportTouchTest` and `ExportAndroidManifestTest` (the cases of an APK shared with the script; damaged manifests), `ExportAndroidTest` (the APK over a made-up player and a temp key folder, the refusals, the shared cases of the bundle), `ExportSigningKeyTest` (the forms of a key in temp folders, never the person's; a real key on macOS; the output folder that would remove one), `ExportApkFileTest` (the APK read back as a phone does; the shared cases of the script), `ExportAppTest` (the export without the script over a fake package and fake tools, its thread, which package can export), `ExportWebTest` (the web page over a fake player and fake tools, the shared streamed cases read back from the pack), `ExportPanelModelTest` (the states, the three kinds, the scene choice and the check over the fakes of `tests/BECore/ExportFakes.h`), `ExportAssetTest` (the shipped asset over those fakes). No test starts the script's export or runs a real tool.
