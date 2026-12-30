# tools/export

Turns an app into a folder that runs without the sources or the build: a desktop package, its macOS app, a package of the editor (macOS app, Windows folder), an app's own macOS app or Windows folder, a macOS or Windows app of a project folder of data, a web page of an app or of a project folder, or an APK of a project folder (`android/CLAUDE.md`). Python, standard library only. `export.py` is the command, `package_desktop.py`, `package_app.py`, `package_windows.py` and `package_web.py` the packaging, `scenes.py` what it leaves out.

## Command

```bash
export.py build (--exe <path> | --project <dir> [--target <name>]) --config debug|release [--platform desktop|web|android]
                [--out <dir>] [--preset <p>] [--shader-dir <dir>] [--exclude-scene <name>]... [--cancel-on-stdin-close] [--dry-run]
                [--app [--arch arm64|x86_64] [--play | [--release-url <url>] [--chat] [--web-player] [--android-player <file>]] [--zip-name <name>.zip] [--require-identity]]
                [--android-player <file> [--host-player <exe>]]
export.py android-player [--out <file>] [--cancel-on-stdin-close] [--dry-run]
export.py run --dir <package>
export.py serve --dir <web package> [--port <p>] [--open] [--cancel-on-stdin-close]
```

- `--exe` takes the executable of a build (what a running editor knows of itself): the first `CMakeCache.txt` above it names the project, its file name the target. A packaged executable has none and cannot export.
- **Build folder** `<project>/build/export/<preset>` (`<preset>-app` with `--app`, whose definitions would stay in the cache for a plain export; `<preset>-app-x86_64` with `--arch x86_64`; `<preset>-play-app` with `--play` on Windows, since the editor's folder caches `BE_WITH_EDITOR=ON`), tests off, never the preset's own `build/<preset>`: building there would overwrite the editor that runs the export. So the first export is a full build. The desktop preset is the host's Ninja preset of `--config` (macOS or Windows; another host needs `--preset`), the web one `web-<config>` on every host ("Web target").
- **Output** `--out`, by default `<project>/dist/<target>-<config>`, on the web `<project>/dist/<target>-web-<config>`.
- `run` (desktop packages only) starts the marker's executable with `--play` in the package's folder, detached, with no standard streams; an app (`--app`) without `--play`: its config says what it starts.

## Serving a web package

`serve` listens on `127.0.0.1` (`--port`, default 0: a free one) through `make_server` of `tools/web/serve.py`, with `manifest.json`'s isolation headers and nothing else of that server (no password, sign-in or match store). It prints `== serve: http://127.0.0.1:<port>/` once it listens and with `--open` then opens that address in the system browser. It lives until cancelled ("Cancel") and so ends with `== export cancelled`; there is no `== export ok:`. A folder that is no web package is refused.

## Output

The editor parses it, so a change here changes `src/Widgets/Export/` too. Stdout, UTF-8, flushed before each child (which writes to the same place):

- `== step <k>/<n>: <name>` per step (`configure`, `build`, `package`), and `$ <command>` before each command; `== serve: <url>` of `serve`;
- the last line is one of `== export ok: <absolute folder>` (of `android-player`, the file), `== export failed: <reason on one line>`, `== export cancelled`.

Exit codes: 0 ok, 1 failed, 2 a wrong command line (no result line), 3 cancelled.

## Cancel

- With `--cancel-on-stdin-close`, a line `cancel` on stdin or its end gives the export up, so a caller that dies does not leave a build running. Without the flag stdin is not read: a run by hand with no input goes on. SIGTERM and Ctrl+C always cancel.
- Children take no input and are stopped as a tree: on POSIX each has a process group, which a cancel signals and, after `KILL_GRACE_SECONDS`, kills with every descendant; on Windows `taskkill /T /F`. A caller that kills the script on a timeout must give it longer than that grace.
- `<out>.partial` is removed and the old package stays.

## Web target

- **Steps:** `configure` first cooks the shaders (the release preset of this OS builds `<target>Cook`, `tools/web/shader_cook.py`; `--shader-dir <folder>` takes a cook that exists, which a host with no desktop preset needs), then clears `ENGINE_WEB_COOKED_DIR` and passes the cooked folder as `ENGINE_WEB_SHADER_DIR` (the second configure keeps it: the staged copies are XML), reads the manifest and checks the output folder before the long build; `package` runs `tools/web/package.py` as a child (so a cancel stops it) with `--app`, `--single-thread` for a preset whose name holds `-single-thread`, and `--web-app <project>/web/app.json` when that file exists. The package is what it writes plus the marker, whose first line is `index.html`.
- It needs the machine's Emscripten SDK of the version the engine pins (`CI/scripts/setup_emsdk.py`); without it the export fails before the configure.
- **Scenes left out:** the `config/` of the engine and the app are copied to `<build folder>/export-content/layer<k>/config` (numbered as a cook's output, times kept), the scenes are cut there, and a second configure points `ENGINE_WEB_COOKED_DIR` at it. The first configure of every export empties that variable, or an earlier export's content would stay in the cache. An app with `web/config/SceneConfig.xml` is refused: the page reads that file over the copies, so the scene would ship.
- The page ships XML (plus the cooked `.shaderbin` files of its shaders) in both configurations: a cook of the whole `config/` needs a desktop build with the same types.

## Package layout (desktop)

| In the package | What |
|----------------|------|
| `<exe>` | the executable, with its runtime libraries and `THIRD_PARTY_NOTICES.txt` beside it |
| `content/engine/`, `content/app/` | `config/` and `assets/` of the two content roots, also when one folder is both |
| `bagi-package.txt` | the marker; its first line is the executable's file name; a **release** package has the second line `app` (a debug one has none) |

The executable reads `content/` only because of the marker (`src/Modules/BECore/FileSystem/CLAUDE.md`, "Content roots and layers"), so the names are written twice: `package_desktop.py` (which owns the two marker lines `package_app.py` and `package_windows.py` use too) and `PackagedContent.h`. The second line `app` moves a release package's writes (saves, `engine.log`, the no-project overlay) to the per-user folder named after the program without `.exe`, so a plain folder next to a double click leaves no file in it; saves an old executable left beside it are not moved.

Left out of the content: dot files and folders, `imgui.ini` (the editor's window layout), `*.artgen.json` (the art pipeline's records) and `*.blendsource.json` (where a model's `.blend` is, `tools/artgen/model3d/CLAUDE.md`, "Live link"). A **release** package ships cooked config (`src/Modules/BECore/Cook/CLAUDE.md`): the packaged executable cooks its own packaged content with `--cook-verify`, so what is checked is what will be read, and each packaged `config/` is replaced by its `layer<k>/config`, `k` counting only the roots that have a `config/`, lowest first. The cook runs in the temp folder, because the executable leaves a log file where it runs. A debug package ships the XML.

Only the manifest's libraries travel: an app adds its own shared ones.

## The macOS app

`export.py build --project . --target BagiPlayer --config release --app` (no `--exclude-scene`, no `--play`) makes the editor as one download for the host: on macOS the app below, on Windows "The Windows package". The build takes the preset `macos-release-editor` (`macos-debug` for `--config debug`; a plain release build has no editor), for one processor (`--arch`, `macos/CLAUDE.md`) and the oldest system of `MINIMUM_SYSTEM`. The output is `<project>/dist/<target>-app` (an app may rename `BagiEngine`, `macos/CLAUDE.md`):

| In the output | What |
|---------------|------|
| `BagiEngine.app/Contents/MacOS/` | the executable and its libraries, nothing else: code is signed, content is sealed |
| `BagiEngine.app/Contents/Resources/` | `bagi-package.txt` (its second line `editor` keeps the program's writes out of the app: `src/Modules/BECore/FileSystem/CLAUDE.md`), `content/engine` (with the JSON of `tools/artgen/presets/` and `workflows/`, which the editor orders art with: `src/Widgets/ArtGen/Gpu/CLAUDE.md`; no script), `content/app` (with the app's `templates/`), `content/platform`, `THIRD_PARTY_NOTICES.txt`, `AppIcon.icns` |
| `BagiEngine.app/Contents/Resources/web-player/` | with `--web-player`, the ready web player (`web/CLAUDE.md` of this folder) |
| `BagiEngine.app/Contents/Resources/android-player/` | with `--android-player`, the ready Android player (`android/CLAUDE.md`) |
| `BagiEngine-<version>-macos-<arch>.zip` | the app, zipped by `ditto` so that executable bits and the signature survive |
| `bagi-package.txt` | the marker of `run` and of a replaceable folder; its first line is the executable inside the app |

The order of the steps matters:

1. Copy. 2. Delete every search path of the binaries that is not relative (`install_name_tool`): the build's point into the checkout, where the friend's machine has nothing and the builder's would hide a missing library; a dependency that is neither a system library nor in `Contents/MacOS` is refused. 3. Sign the binaries ("Signing" of `macos/CLAUDE.md`), libraries first: the system kills a program changed after its signature. 4. Run the app's executable `--cook=<temp> --cook-verify` and copy only the `.shaderbin` files beside their sources, because a friend's machine has no `slangc` or `spirv-cross`; the configs stay XML, which the editor's panels edit. 5. Only then write `content/platform/config/`, which the cook must not read: `macos/config/` (Metal through `SdlGpuRendererBackend`; no Vulkan instance is created, the bundle carries `libvulkan.1.dylib` only because the executable links it, and no MoltenVK), with `--release-url` `ReleaseConfig.xml` (the address and the build of this package, the number of `CFBundleVersion`: `src/Widgets/EditorLayout/AppUpdate/CLAUDE.md`, "The check for a newer release") and with `--chat`, `EditorConfig.xml`. 6. Sign the bundle with the same identity, verify it, zip it.

**`--chat` and `--zip-name`** (macOS, the editor's app; refused on Windows and, for `--chat`, with `--play`): `--chat` (the name stays) writes `content/platform/config/EditorConfig.xml` with `workspace="Chat"`, so the app opens the Chat workspace of the Desktop layout (the chat windows and the Viewport); nothing is connected until a chat begins (its Begin button starts the MCP server first when it is off) (`src/Widgets/EditorLayout/CLAUDE.md`, "The choice"). `--zip-name` is the zip's file name, ending `.zip`, no folder, instead of the default, so a CI job can name the file it hands on.

**Versions in `Info.plist`** (the editor's and an app's macOS app): `CFBundleShortVersionString` is the engine version in the editor's app and the app's own `version` of the manifest (`VERSION` of `be_add_app_executable`, default the engine's) in an app's macOS app, which people see; `CFBundleVersion` is the commit count of HEAD (`git rev-list --count`) of the app's repository (the engine's for the editor), the rule of the APK's version code (`tools/mobile/apk_target.py`). The site orders a page's apps by it, refuses one that is not a whole number above its newest and names the file after it, so a dotted version is refused (422). Outside a git checkout it is 1. An app with a changelog gives both apps its own version and `BagiEngineVersion` the engine's (`tools/changelog/CLAUDE.md`, "An app's changelog").

`Info.plist` is written by hand: `plistlib` needs `pyexpat` ("Scenes left out"). Both macOS apps also carry the `apple.usage` texts of the app's `permissions.json` (`app_permissions.py`; format: `NEW_APP.md`): the editor's runs the app's code, and macOS ends a program that uses a protected device without its text.

## An app's macOS app

`export.py build --project . --target <T> --config debug|release --app --play` makes `<T>.app` and `<T>-macos-<arch>.zip` (no version in the name, so a CI job can name the file it hands on) in `<project>/dist/<target>-app`. The `.app` is the macOS form of `--app --play` (Windows: "An app's Windows package"); no `--release-url`. It is made as the editor's app, with these differences:

- The build takes the plain preset (`macos-release` / `macos-debug`), so a release has no editor. The bundle is named after the target, its id is `dev.bagiengine.<target>` (lower case, letters and digits, a leading `bagi` cut).
- The marker's second line is `app`: the writes go to a per-user folder under the executable's name, so two apps share no saves.
- `content/` has `config/` and `assets/` only. A release ships the cooked config, as a desktop package does; a debug one the XML and the cooked shaders.
- `content/platform/config/ApplicationConfig.xml` is the file the app reads (the app root's, else the engine's) with `renderer` and `fallbackRenderer` of `macos/config/` and `mode="Play"`, the rest kept: the app's window and colour stay, and an app without a file of its own does not open in the editor. It is XML in a release too, and the upper layer wins over the cooked file.

**Publish, bundle ids and signing** (the certificate, `--require-identity`, the site's pages and their ids): `macos/CLAUDE.md`.

**The icon** of either app is `<app root>/macos/AppIcon.icns` when the app has one, else `macos/AppIcon.icns` here, copied before the bundle is signed. The Windows executable gets its icon and its version resource from the build (`cmake/BagiWindowsResource.cmake`): `<app root>/windows/AppIcon.ico`, else `windows/AppIcon.ico` here.

ctest `BagiDemoAppSmoke` runs the demo's app (`tools/demo/CLAUDE.md`, "Tests").

## A project's app

`export.py build --project <project folder> --config debug|release --app --play` makes a project folder of data (`tools/player/CLAUDE.md`), a `--project` with a `project.xml` and no `--target`, into an app in `<project>/dist/<Name>-app`: `<Name>.app` and `<Name>-macos-<arch>.zip` on macOS, on Windows as `windows/CLAUDE.md`, "A project's app". For macOS the engine's `BagiPlayer` is built in `<engine>/build/export/<preset>-app` and packaged as an app's macOS app, with these differences:

- **Name** (`data_project.py`; `ExportProject.cpp` of `src/Widgets/Export/` follows it, and `tests/name_cases.json` holds both): the manifest's `name` without `/ \ : * ? " < > |` and control characters, runs of ASCII white space made one space, no spaces or dots at the ends, cut to `MAX_NAME_LENGTH` code points. Refused when empty or, in any letter case, `Player`, `Editor`, `shader-cache` (the engine's own per-user folders), `BagiEngine` (the editor's bundle and zip name) or `android-signing` (`android/CLAUDE.md`). The bundle id is made as an app's from that name; a name outside ASCII adds FNV-1a 32 of its UTF-8 bytes in hex, which the id drops. A name that gives the id of the editor or the player (`Edit or`, `BagiPlayer`) is refused too.
- **A copy ships**, staged in a temp folder: `config/`, `assets/`, `project.xml`, `macos/AppIcon.icns`, `permissions.json`. The built player opens it first (`--project=<copy> --cook-verify`): it reads the manifest strictly, refuses newer content and migrates older content in the copy, so the source is never written.
- `content/app` is the copy with `project.xml` at its root, from which `BagiPlayer` takes its name and start scene (`src/Modules/BECore/FileSystem/CLAUDE.md`, "Content roots and layers"). The player's own content does not ship: it is one `SceneConfig.xml`, which the project's replaces.
- What the manifest, the scenes or the output folder can refuse is refused before the configure; for the app, so is a missing `--app --play`.
- The version is the engine's; `CFBundleVersion` counts the commits of the project folder's repository.
- A downloaded macOS editor makes the same app with no script, in C++ (`src/Widgets/Export/CLAUDE.md`, "The export without the script"): a change of this form is made there too.

## A project's web page

`export.py build --project <project folder> --platform web` puts the project beside a ready web build of `BagiPlayer`: `web/CLAUDE.md` of this folder.

## A project's APK

`export.py build --project <project folder> --platform android` packs `BagiPlayer` and the project into an APK: `android/CLAUDE.md` of this folder.

## The Windows package

`windows/CLAUDE.md`, under the same heading.

## An app's Windows package

`windows/CLAUDE.md`, under the same heading.

## Scenes left out

`--exclude-scene` (once per scene) takes the names of the child elements of `<scenes>` in the `SceneConfig.xml` of the highest content root that has one, which is the file the app reads (`scenes.py`). Only those elements are cut from the **packaged** copy, before the cook; every asset still ships, because a name built in code cannot be seen. The sources are never touched.

Refused, with the old package kept: an unknown name, the first scene (the app opens on it), a top file that is only a `.bin` (nothing to edit), no such file, and one that does not parse. A switch by name to a cut scene is not checked.

`scenes.py` reads the file with patterns, not `xml.etree`: a Homebrew Python can lack a working `pyexpat`, and expat refuses a `--` inside a comment, which the engine accepts.

## Manifest

`<build folder>/export/<Target>.json`, written at generate time for every app executable of a Ninja build (`cmake/BagiExport.cmake`). A web one has `target`, `engineRoot` and `appRoot`. A desktop one has also `version` (the app's, `x.y.z`; a manifest of an older build lacks it, and the app's macOS app then takes the engine's), `executable`, `notices` and `libraries`, a list of `{source, name}`: `name` is the file name the executable asks the system's loader for, which is not always the name of the source file. Every file it names must exist, else the target is not built. `libraries` also has the shared codecs SDL_image loads by name (WebP; TIFF where the system reads none): no binary links them, so nothing that reads the executable would find them. ctest `BagiExportLibraries` holds every desktop manifest of the build to the names SDL_image was compiled with.

## Safety of the output folder

The export replaces the output folder as a whole, so it refuses, before it writes anything:

- a folder that exists, is not empty and has no marker (the owner's files);
- one that is or contains the project or a content root (a package there would replace the sources; on the web the `web/` folders of the engine and the app are roots too);
- one inside a content root's `config/` or `assets/` (the app would read the package as content) or inside the export's build folder.

The checks compare the folders themselves, so a link or another letter case is refused too. The package is made in `<out>.partial` and replaces the old one only after every step succeeded; both siblings obey the first rule, and the marker is written first into `.partial`, which lets a later export remove the left-over of a killed one.

## Tests

`.venv/bin/python -m pytest tools/export/tests`: a fake built app in a temp folder and a fake runner for the commands (fakes for `otool`, `security` and the import reader); no build is made. The cancel cases start real processes, the serve cases a real server on a free port.

The game's Windows zip is run for real by ctest `BagiDemoWindowsPlaySmoke` (`tools/demo/tests/`, Windows, label `extended`, `TIMEOUT` of a full release build): the real export of `BagiDemo`, then the zip as a friend's PC runs it (`tools/demo/CLAUDE.md`, "Tests"). The editor's Windows zip is checked only through its layout (`BagiEditorFlatAppSmoke`).
