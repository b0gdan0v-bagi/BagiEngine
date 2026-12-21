# tools/export

Turns an app into a folder that runs without the sources or the build: a desktop package, its macOS app, a package of the editor (macOS app, Windows folder) or a web page. Python, standard library only. `export.py` is the command, `package_desktop.py`, `package_app.py`, `package_windows.py` and `package_web.py` the packaging, `scenes.py` what it leaves out.

## Command

```bash
export.py build (--exe <path> | --project <dir> --target <name>) --config debug|release [--platform desktop|web]
                [--out <dir>] [--preset <p>] [--shader-dir <dir>] [--exclude-scene <name>]... [--cancel-on-stdin-close] [--dry-run]
                [--app [--play | [--release-url <url>] [--chat]] [--zip-name <name>.zip] [--require-identity]]
export.py run --dir <package>
export.py serve --dir <web package> [--port <p>] [--open] [--cancel-on-stdin-close]
```

- `--exe` takes the executable of a build (what a running editor knows of itself): the first `CMakeCache.txt` above it names the project, its file name the target. A packaged executable has none and cannot export.
- **Build folder** `<project>/build/export/<preset>` (`<preset>-app` with `--app`, with or without `--play`, whose definitions would stay in the cache for a plain export), tests off, never the preset's own `build/<preset>`: building there would overwrite the editor that runs the export. So the first export is a full build. The desktop preset is the host's Ninja preset of `--config` (macOS or Windows; another host needs `--preset`), the web one `web-<config>` on every host ("Web target").
- **Output** `--out`, by default `<project>/dist/<target>-<config>`, on the web `<project>/dist/<target>-web-<config>`.
- `run` (desktop packages only) starts the executable the marker names with `--play`, the package as its working folder, detached and with no standard streams; an app (`--app`) without `--play`, since its own config says what it starts.

## Serving a web package

`serve` listens on `127.0.0.1` (`--port`, default 0: a free one) through `make_server` of `tools/web/serve.py`, with the isolation headers `manifest.json` asks for and nothing else of that server: the `BASIC_AUTH_*`, sign-in and match store of the environment are not read. It prints `== serve: http://127.0.0.1:<port>/` once it listens and with `--open` then opens that address in the system browser. It lives until cancelled ("Cancel") and so ends with `== export cancelled`; there is no `== export ok:`. A folder without the marker, or a desktop package, is refused.

## Output

The editor parses it, so a change here changes `src/Widgets/Export/` too. Stdout, UTF-8, flushed before each child (which writes to the same place):

- `== step <k>/<n>: <name>` per step (`configure`, `build`, `package`), and `$ <command>` before each command; `== serve: <url>` of `serve`;
- the last line is one of `== export ok: <absolute folder>`, `== export failed: <reason on one line>`, `== export cancelled`.

Exit codes: 0 ok, 1 failed, 2 a wrong command line (no result line), 3 cancelled.

## Cancel

- With `--cancel-on-stdin-close`, a line `cancel` on stdin or its end gives the export up, so a caller that dies does not leave a build running. Without the flag stdin is not read: a run by hand with no input goes on. SIGTERM and Ctrl+C always cancel.
- Children take no input. On POSIX each runs in a process group of its own, and a cancel signals the group (ninja then ends its compilers, which have groups of their own), waits `KILL_GRACE_SECONDS`, then kills the group and every descendant listed before the signal. On Windows it is `taskkill /T /F`. A caller that kills the script on a timeout must give it longer than that grace.
- `<out>.partial` is removed and the old package stays.

## Web target

- **Steps:** `configure` first cooks the shaders (the release preset of this OS builds `<target>Cook` in `<project>/build/<preset>`, `tools/web/shader_cook.py`; `--shader-dir <folder>` takes a cook that exists, and a host with no desktop preset needs it), then clears `ENGINE_WEB_COOKED_DIR` and passes the cooked folder as `ENGINE_WEB_SHADER_DIR` (the second configure keeps it: the staged copies are XML), reads the manifest and checks the output folder before the long build; `package` runs `tools/web/package.py` as a child (so a cancel stops it) with `--app`, `--single-thread` for a preset whose name holds `-single-thread`, and `--web-app <project>/web/app.json` when that file exists. The package is what it writes plus the marker, whose first line is `index.html`.
- It needs the machine's Emscripten SDK of the version the engine pins (`CI/scripts/setup_emsdk.py`); without it the export fails before the configure.
- **Scenes left out:** the `config/` of the engine and the app are copied to `<build folder>/export-content/layer<k>/config` (numbered as a cook's output, times kept), the scenes are cut there, and a second configure points `ENGINE_WEB_COOKED_DIR` at it. That variable already replaces those two folders in the page's content, so CMake needs no option of its own; the first configure of every export empties it, or an earlier export's content would stay in the cache. An app with `web/config/SceneConfig.xml` is refused: the page reads that file over the copies, so the scene would ship.
- The page ships XML (plus the cooked `.shaderbin` files of its shaders) in both configurations: a cook of the whole `config/` needs a desktop build with the same types.
- It does not go through `tools/web/build_and_deploy.py`: that script takes no build folder, so the content override would stay in the cache of the developer's `build/web-*`.

## Package layout (desktop)

| In the package | What |
|----------------|------|
| `<exe>` | the executable, with its runtime libraries and `THIRD_PARTY_NOTICES.txt` beside it |
| `content/engine/`, `content/app/` | `config/` and `assets/` of the two content roots, also when one folder is both |
| `bagi-package.txt` | the marker; its first line is the executable's file name |

The executable reads `content/` only because of the marker (`src/Modules/BECore/FileSystem/CLAUDE.md`, "Content roots and layers"), so the names are written twice: `package_desktop.py` and `PackagedContent.h`.

Left out of the content: dot files and folders, `imgui.ini` (the editor's window layout) and `*.artgen.json` (the art pipeline's records). A **release** package ships cooked config (`src/Modules/BECore/Cook/CLAUDE.md`): the packaged executable cooks its own packaged content with `--cook-verify`, so what is checked is what will be read, and each packaged `config/` is replaced by its `layer<k>/config`, `k` counting only the roots that have a `config/`, lowest first. The cook runs in the temp folder, because the executable leaves a log file where it runs. A debug package ships the XML.

Only the libraries the manifest lists travel: an app that links shared libraries of its own has to add them.

## The macOS app

`export.py build --project . --target BagiPlayer --config release --app` (no `--exclude-scene`, no `--play`) makes the editor as one download for the host: on macOS the app below, on Windows "The Windows package". The build takes the preset `macos-release-editor` (`macos-debug` for `--config debug`; a plain release build has no editor), for Apple silicon and the oldest system of `MINIMUM_SYSTEM`. The output is `<project>/dist/<target>-app`:

| In the output | What |
|---------------|------|
| `BagiEngine.app/Contents/MacOS/` | the executable and its libraries, nothing else: code is signed, content is sealed |
| `BagiEngine.app/Contents/Resources/` | `bagi-package.txt` (its second line `editor` keeps the program's writes out of the app: `src/Modules/BECore/FileSystem/CLAUDE.md`), `content/engine`, `content/app` (with the app's `templates/`), `content/platform`, `THIRD_PARTY_NOTICES.txt`, `AppIcon.icns` |
| `BagiEngine-<engine version>-macos-arm64.zip` | the app, zipped by `ditto` so that executable bits and the signature survive |
| `bagi-package.txt` | the marker of `run` and of a replaceable folder; its first line is the executable inside the app |

The order of the steps matters:

1. Copy. 2. Delete every search path of the binaries that is not relative (`install_name_tool`): the build's point into the checkout, where the friend's machine has nothing and the builder's would hide a missing library; a dependency that is neither a system library nor in `Contents/MacOS` is refused. 3. Sign the binaries ("Signing"), libraries first: the system kills a program changed after its signature. 4. Run the app's executable `--cook=<temp> --cook-verify` and copy only the `.shaderbin` files beside their sources, because a friend's machine has no `slangc` or `spirv-cross`; the configs stay XML, which the editor's panels edit. 5. Only then write `content/platform/config/`, which the cook must not read: `macos/config/` (Metal through `SdlGpuRendererBackend`: the window is made without `SDL_WINDOW_VULKAN`, nothing creates a Vulkan instance, so the bundle carries `libvulkan.1.dylib` only because the executable links it and no driver (no MoltenVK); the smokes hide every driver), with `--release-url` `ReleaseConfig.xml` (the address and the build of this package, the number of `CFBundleVersion`: `src/Widgets/EditorLayout/CLAUDE.md`, "The check for a newer release") and with `--chat`, `EditorConfig.xml`. 6. Sign the bundle with the same identity, verify it, zip it.

**`--chat` and `--zip-name`** (macOS, the editor's app; refused on Windows and, for `--chat`, with `--play`): `--chat` (the name stays) writes `content/platform/config/EditorConfig.xml` with `workspace="Chat"`, so the app opens the Chat workspace of the Desktop layout (the chat windows and the Viewport); nothing is connected until a chat begins (its Begin button starts the MCP server first when it is off) (`src/Widgets/EditorLayout/CLAUDE.md`, "The choice"). `--zip-name` is the zip's file name, ending `.zip`, no folder, instead of `BagiEngine-<engine version>-macos-arm64.zip`, so a CI job can name the file it hands on.

**Versions in `Info.plist`** (the editor's and an app's macOS app): `CFBundleShortVersionString` is the engine version in the editor's app and the app's own `version` of the manifest (`VERSION` of `be_add_app_executable`, default the engine's) in an app's macOS app, which people see; `CFBundleVersion` is the commit count of HEAD (`git rev-list --count`) of the app's repository (the engine's for the editor), the rule of the APK's version code (`tools/mobile/apk_target.py`). The site orders a page's apps by it, refuses one that is not a whole number above its newest and names the file after it, so a dotted version is refused (422). Outside a git checkout it is 1.

`Info.plist` is written by hand: `plistlib` needs `pyexpat` ("Scenes left out").

## Signing

A macOS app is signed with the certificate "BagiEngine Mac" of the keychain, or the one `BAGIENGINE_MAC_IDENTITY` names (`-`: ad hoc). `export.py` looks for it before the configure (never in a dry run or on Windows) and without it signs ad hoc and says so; `--require-identity`, which the pipelines `macos` and `editor` pass, makes that a failure. `package_app.package()` signs ad hoc unless given `identity=`, so the app smoke tests never use the key.

- macOS keeps an app's permissions over a new build that meets the app's designated requirement, `identifier "<bundle id>" and certificate root = H"<hash>"` (`codesign -d -r-`, printed by an export that signs with a certificate). So every CI Mac has the same certificate, and a new certificate means every installed app is installed again by hand.
- The apps signed ad hoc before never update themselves: the first build with the certificate is installed by hand.
- No hardened runtime: its library validation needs a Team ID. Nothing is notarised, so a downloaded app is still opened past Gatekeeper by hand.
- The key is in no repository, worker or commit, and a loop never signs with it.

## An app's macOS app

`export.py build --project . --target <T> --config debug|release --app --play` makes `<T>.app` and `<T>-macos-arm64.zip` (no version in the name, so a CI job can name the file it hands on) in `<project>/dist/<target>-app`. macOS only, no `--release-url`. It is made as the editor's app, with these differences:

- The build takes the plain preset (`macos-release` / `macos-debug`), so a release has no editor. The bundle is named after the target, its id is `dev.bagiengine.<target>` (lower case, letters and digits, a leading `bagi` cut).
- The marker's second line is `app`: the writes go to a per-user folder under the executable's name, so two apps share no saves.
- `content/` has `config/` and `assets/` only. A release ships the cooked config, as a desktop package does; a debug one the XML and the cooked shaders.
- `content/platform/config/ApplicationConfig.xml` is the file the app reads (the app root's, else the engine's) with `renderer` and `fallbackRenderer` of `macos/config/` and `mode="Play"`, the rest kept: the app's window and colour stay, and an app without a file of its own does not open in the editor. It is XML in a release too, and the upper layer wins over the cooked file.

**Publish:** `app_target.py --publish <page> [--file ZIP]` (no `--file`: `$TODO_PUBLISH_FILE`) uploads a zip that this command made and signed, and neither builds nor signs: the people who try it get the bytes that were tried. Two pipelines of `pipelines.toml` publish an **editor** app (not an app's macOS app), each after the owner's try: `macos` builds the demo's (`--target BagiDemo --app --chat --zip-name`) and publishes it to `demo-macos`; `editor` builds the plain one (`--target BagiPlayer --app --zip-name`, no `--chat`: the program of this section with `content/app/templates/`, where File > New app and Open project work) and publishes it to `editor-macos`. The demo's app has no projects. Each build passes `--release-url` of the page it publishes to (`https://<site>/api/v1/apps/<page>/latest`), so an app asks its own page. Before any upload it refuses a file that is no zip of one `<Name>.app` with `Contents/Info.plist` and an executable in `Contents/MacOS/`, then the gate of the APK (`tools/alltests/publish_gate.py`: no `todo/` branch, the worktree at `TODO_BUILD_SHA`, a green full run, run when the commit has none). It goes through the Drive to `site_upload.MACOS_APP` with the access `approved` (`tools/web/DEPLOY.md`, "A site page"); exit 0, 1 a refusal (one `error:` line), 2 a bad argument.

**Bundle ids:** an app's macOS app `dev.bagiengine.<target>` ("An app's macOS app"); the editor's app `dev.bagiengine.editor`, except a target in `EDITOR_BUNDLE_IDS` of `package_app.py`: `BagiDemo` gets `dev.bagi.demoeditor` (the site's page `demo-macos` expects it), `BagiPlayer` gets `dev.bagi.editor` (page `editor-macos`), so the two apps share no settings or permissions on a Mac. A page's id gets a row there, never a guess from the name.

**The icon** of either app is `<app root>/macos/AppIcon.icns` when the app has one, else `macos/AppIcon.icns` here, copied before the bundle is signed. The Windows executable gets its icon and its version resource from the build (`cmake/BagiWindowsResource.cmake`): `<app root>/windows/AppIcon.ico`, else `windows/AppIcon.ico` here, made once from the macOS icon's PNG sizes up to 256 px.

ctest `BagiDemoAppSmoke` runs the demo's app (`tools/demo/CLAUDE.md`, "Tests").

## The Windows package

The same command on Windows. The build takes `windows-clang-release` (`windows-clang-debug`) with the editor on and everything inside the executable: the static release C runtime, SDL, SDL_image and its codecs (the shape of the mixin `asan-windows-crt` of `CMakePresets.json`), because a clean Windows has no compiler runtime. In `<project>/dist/<target>-app`:

| In the output | What |
|---------------|------|
| `BagiEngine/` | `BagiEngine.exe` (the target's executable under this name), its libraries (`vulkan-1.dll`), `THIRD_PARTY_NOTICES.txt`, `bagi-package.txt` with the second line `editor`, `content/` as in the app |
| `BagiEngine-<engine version>-windows-x64.zip` | that folder under its name; unsigned, no installer |
| `bagi-package.txt` | the marker of `run`; its first line is the executable in the folder |

1. Copy the program. 2. Refuse, before the long copies, a binary that would not load on a friend's machine: `pe_imports.py` reads what the exe and every library import (delay loads too). Refused are a compiler runtime by name and, when the package does not hold it, a DLL that lies beside the build's executable or the Vulkan loader, which Windows has only with a GPU driver. No allow list of Windows' own libraries: an incomplete one would refuse a good package. 3. Copy the content. 4. Cook the shaders with the packaged executable. 5. Write `content/platform/config/`: `windows/config/` (Vulkan, the SDL renderer when it cannot start) and with `--release-url` `ReleaseConfig.xml` (the build in it is the engine's commit count, as on macOS). 6. Zip.

Nothing of this has run on Windows yet; `BagiEditorFlatAppSmoke` (`tools/player/CLAUDE.md`, "Tests") runs the layout from a build of the host.

## Scenes left out

`--exclude-scene` (once per scene) takes the names of the child elements of `<scenes>` in the `SceneConfig.xml` of the highest content root that has one, which is the file the app reads (`scenes.py`). Only those elements are cut from the **packaged** copy, before the cook; every asset still ships, because a name built in code cannot be seen. The sources are never touched.

Refused, with the old package kept: an unknown name, the first scene (the app opens on it), a top file that is only a `.bin` (nothing to edit), no such file, and one that does not parse. A scene the app's code or content switches to by name is not checked.

`scenes.py` reads the file with patterns, not `xml.etree`: a Homebrew Python can lack a working `pyexpat`, and expat refuses a `--` inside a comment, which the engine accepts.

## Manifest

`<build folder>/export/<Target>.json`, written at generate time for every app executable of a Ninja build (`cmake/BagiExport.cmake`). A web one has `target`, `engineRoot` and `appRoot`. A desktop one has also `version` (the app's, `x.y.z`; a manifest of an older build lacks it, and the app's macOS app then takes the engine's), `executable`, `notices` and `libraries`, a list of `{source, name}`: `name` is the file name the executable asks the system's loader for, which is not always the name of the source file. Every file it names must exist, else the target is not built.

## Safety of the output folder

The export replaces the output folder as a whole, so it refuses, before it writes anything:

- a folder that exists, is not empty and has no marker (the owner's files);
- one that is or contains the project or a content root (a package there would replace the sources; on the web the `web/` folders of the engine and the app are roots too);
- one inside a content root's `config/` or `assets/` (the app would read the package as content) or inside the export's build folder.

The checks compare the folders themselves, not their spelling, so a link or another letter case is refused too. The package is made in `<out>.partial` and takes the place of the old one (moved to `<out>.previous` for that moment) only after every step succeeded: a failed or cancelled export leaves the old package as it was. Both siblings obey the first rule. The marker is written first into `<out>.partial`, which is what lets a later export remove the left-over of a killed one.

## Tests

`.venv/bin/python -m pytest tools/export/tests`: a fake built app in a temp folder and a fake runner for the commands (a fake `otool` and `security` for the app, a fake import reader for the Windows package); no build is made. The cancel cases start real processes, the serve cases a real server on a free port.
