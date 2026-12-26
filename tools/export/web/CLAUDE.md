# The web page of a project folder

A project folder of data (`tools/player/CLAUDE.md`) made into a static web page, with no wrapper app. `export.py` runs the steps, `web_project.py` fills the page.

```bash
python3 tools/export/export.py build --project <project folder> --platform web --config debug|release [--out <dir>] [--preset <p>] [--dry-run]
```

The output is `<project>/dist/<Name>-web-<config>` (`<Name>`: "A project's app" of `../CLAUDE.md`) with `<Name>-web.zip` inside it, the page with `index.html` at its root. The output lines, the cancel, the safety of the folder and `export.py serve` are those of every export (`../CLAUDE.md`). `--exclude-scene` and `--shader-dir` are refused.

## Steps

The page is one ready player, the same for every project: `BagiPlayer` built for the web with no project in it. The project travels beside it in a pack, because the index of Emscripten's `.data` is compiled into the page's script.

1. `configure`: this OS's release preset builds `BagiPlayerCook`. That desktop player opens a staged copy of the project with `--cook-verify`: it reads the manifest strictly, refuses newer content, migrates older content in the copy and cooks the project's shaders. Then `web-<config>-single-thread` is configured into `<engine>/build/export/<preset>-player` with `BAGI_PLAYER_WEB_BARE=ON` and the cooked shaders of the player.
2. `build`: the bare player.
3. `package`: `tools/web/package.py` writes the player's page into a temp folder and `web_project.py` turns a copy of it into the project's.

It needs a macOS or Windows host with the Emscripten SDK the engine pins; a project with shaders of its own also needs `slangc` and `spirv-cross`.

## What the export puts on the page

The pack is `project.json` and `project.data` (the format: `web/CLAUDE.md`, "A packed project").

- **In it:** `project.xml`, `config/` and `assets/` of the migrated copy.
- **Left out:** what no page reads (dot files, `imgui.ini`, the records of the art and model tools, `.slang` and `.slangh` sources, `macos/`, `web/`, `permissions.json`).
- **Shaders:** a page compiles none, so each `.shader` of the project goes with its cooked `.shaderbin`, and one with no cooked file is refused. A source of the project that replaces one of the engine's by name changes the engine's shaders too, so then every cooked shader goes.
- **`config/ApplicationConfig.xml`** of a project wins over the page's web overlay, so it takes the overlay's `renderer` and `fallbackRenderer` and `mode="Play"`.
- **Streamed files** (`tools/web/CLAUDE.md`, "Streamed folders") are published in `streamed/` beside the page and their index goes into the pack. A scene that names one is refused.
- **Name and icon:** the project's `web/app.json`, in the format of an app's (`tools/web/CLAUDE.md`, "The web app file"); without it the manifest's `name` and generated icons. They go into `manifest.webmanifest`, `icons/` and the title of `index.html`. The tab keeps that title: on a packed page the window sets none.
- **`manifest.json`** lists the files of the page, so a new file of the export is listed too. What the export adds has no `.gz` / `.br` copy: the pack is mostly compressed media, and brotli over a large one takes minutes. `index.html` gets its copies again, since a stale one would be served in its place.

## The player the editor carries

A downloaded editor has no compiler, so its macOS app carries the page that its own export fills.

```bash
python3 tools/export/export.py build --project . --target BagiPlayer --config release --app --web-player
```

It is the bare player of "Steps", in the same build folder, always release and single-thread: the Export window of a package offers no configuration. Only the engine's `BagiPlayer` editor on macOS takes it, and the Emscripten SDK is looked for before any command.

| In `BagiEngine.app/Contents/Resources/web-player/` | What |
|----------------------------------------------------|------|
| `page/` | the folder `package.py` wrote, whole |
| `ApplicationConfig.xml` | the engine's `web/config/ApplicationConfig.xml`, whose renderers a project's own application config takes on a page |

The editor fills that page without the script (`src/Widgets/Export/ExportWeb.cpp`), so what the export puts on the page, below and in "What the export puts on the page", is written twice and changed together.

The page has no `.gz` / `.br` copies (`package.py --no-compressed`): they would not shrink in the download's zip, and the editor, which changes `index.html`, has no compressor to make its copies again.

## What a host has to do

Serve the folder's files as they are, over `http://` or `https://` (a page opened as `file://` cannot fetch its project), with `.wasm` as `application/wasm`. It needs no special header.

## Tests

`../tests/test_web_project.py` (the page from a made-up build and cook) and the project folder cases of `../tests/test_export_command.py`; neither builds anything. The editor's writer: `ExportWebTest` of `tests/BECore/`, which reads the streamed cases of `../tests/web_page_cases.json` as the script's tests do. A made page is played in a browser by `../../web/tests/project_page_smoke.py` (`../../web/tests/CLAUDE.md`).
