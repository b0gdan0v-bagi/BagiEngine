# tools/export/windows

The Windows packages of `tools/export` (`package_windows.py`); the command, the content and the rest of the layout: `tools/export/CLAUDE.md`. The folder also holds `AppIcon.ico` (the default icon) and `config/`, the platform layer.

## The Windows package

The same command on Windows. The build takes `windows-clang-release` (`windows-clang-debug`) with the editor on and everything inside the executable: the static release C runtime, SDL, SDL_image and its codecs (the shape of the mixin `asan-windows-crt` of `CMakePresets.json`), because a clean Windows has no compiler runtime. In `<project>/dist/<target>-app`:

| In the output | What |
|---------------|------|
| `BagiEngine/` | `BagiEngine.exe` (the target's executable under this name), its libraries (`vulkan-1.dll`), `THIRD_PARTY_NOTICES.txt`, `bagi-package.txt` with the second line `editor`, `content/` as in the app |
| `BagiEngine-<version>-windows-x64.zip` | that folder under its name; unsigned, no installer. `<version>` is the engine's, an app's own when it has a changelog |
| `bagi-package.txt` | the marker of `run`; its first line is the executable in the folder |

1. Copy the program. 2. Refuse, before the long copies, a binary that would not load on a friend's machine: `pe_imports.py` reads what the exe and every library import. Refused are a compiler runtime by name and, when the package does not hold it, a DLL that lies beside the build's executable or the Vulkan loader, which Windows has only with a GPU driver: the build deploys it from `VULKAN_SDK\Bin` or `external/Vulkan-Loader/Windows/Bin` (its README), and an export without one is refused. No allow list of Windows' own libraries: an incomplete one would refuse a good package. 3. Copy the content. 4. Cook the shaders with the packaged executable. 5. Write `content/platform/config/`: `windows/config/` (Vulkan, the SDL renderer when it cannot start) and with `--release-url` `ReleaseConfig.xml` (the build in it is the engine's commit count, as on macOS). 6. Zip.

Every Windows `--app` export says before its result that the program has no signature and what Windows may show on another PC. The line holds no mark of an error or a warning, which the editor's panel would count (`src/Widgets/Export/ExportLog.cpp`).

The editor's zip has not run on Windows (`BagiEditorFlatAppSmoke`, `tools/player/CLAUDE.md`, "Tests", runs its layout from a build of the host); the game's zip below has (`BagiDemoWindowsPlaySmoke`).

## An app's Windows package

`export.py build --project . --target <T> --config debug|release --app --play` on Windows makes `<T>/` and `<T>-windows-x64.zip` (no version in the name, so a CI job can name the file it hands on) in `<project>/dist/<target>-app`. Made as the editor's package, with these differences:

- The build takes the plain preset (`windows-clang-release`: no editor) with the static definitions of the editor's, in `build/export/<preset>-play-app`; `--chat`, `--zip-name`, `--release-url` and `--require-identity` are refused.
- `<T>/<T>.exe` (the manifest's name) with its libraries and `THIRD_PARTY_NOTICES.txt`; the first line of the top marker is `<T>/<T>.exe`, the folder's own marker of a release package has the second line `app` (a debug one has none). `content/` has `config/` and `assets/` only. A release ships the cooked config (the packaged executable cooks it), a debug one the XML and the cooked shaders.
- `content/platform/config/ApplicationConfig.xml` is the file the app reads (the app root's, else the engine's) with `renderer` and `fallbackRenderer` of `windows/config/` and `mode="Play"`; the imports are checked as for the editor's.
- A release package has the marker's second line `app`, so the game's saves and `engine.log` go to the user folder named after the program without `.exe` (`%APPDATA%\BagiEngine\<T>`), never into the package folder; a debug package has none and keeps writing beside the executable.
- The executable's icon and version come from the build (`cmake/BagiWindowsResource.cmake`): `<app root>/windows/AppIcon.ico` else `windows/AppIcon.ico` here, and the app's `VERSION`.

## A project's app

`export.py build --project <project folder> --config debug|release --app --play` on Windows makes `<Name>/<Name>.exe` and `<Name>-windows-x64.zip` in `<project>/dist/<Name>-app`, with no wrapper of the project's own. The name and the staged copy the player checks: `tools/export/CLAUDE.md`, "A project's app". The layout is that of an app's Windows package above, with these differences:

- What is built is the engine's `BagiPlayer`, in `<engine>/build/export/<preset>-play-app`; the imports are checked against that build's folder.
- The built program is copied as `<Name>.exe` (a name with a dot stays whole) and gets the name, the engine's version, since a project has none of its own, and `<project>/windows/AppIcon.ico` when there is one; without it the engine's icon of the build stays.
- `content/app/` holds the project's `config/`, `assets/` and `project.xml`.
- A name whose part before the first dot is a device name of Windows (`CON`, `NUL`, `COM1`, ...), which no file can have, and an icon file that does not parse are refused before the configure. The macOS app of such a project is not affected.

ctest `BagiPlayerWindowsProjectSmoke` (`tools/player/CLAUDE.md`, "Tests") runs this app for real.

## The name and the icon of a built executable

`pe_resources.brand` rewrites the caller's copy of a PE32+ executable on any host: its version resource (the fields of `cmake/BagiWindowsResource.cmake`) and, given an `.ico`, its icons; every other resource keeps its bytes.

- The whole resource tree goes into a new `.rsrc` at the end of the image, and the linker's section stays as `.oldrsrc`: a linker puts `.reloc` behind `.rsrc`, so a tree that grew in place would move sections.
- The output depends on the input alone, so that an exporter in C++ can be held to the same bytes.
- Brand before signing: a signed file is refused, as are one without resources, with data past its last section (the new section would bury it) or with no room for one more section header. A refused file is not written.
