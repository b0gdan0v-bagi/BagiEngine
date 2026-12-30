# Web Tools Guidelines

## Overview

Python tools for the browser build (CMake side: `cmake/BagiWeb.cmake`, presets `web-release` / `web-debug` (threaded, the default) and `web-*-single-thread`, `.claude/rules/cmake-rules.md`; the page is `web/shell.html`). Standard library only (Python 3.10+; `brotli` when it imports). Nothing here names an app apart from `BagiStress` as the default. The real build is checked by the browser smoke (`tests/CLAUDE.md`).

| File | Purpose |
|------|---------|
| `package.py` | A web build's `<app>.html` / `.js` / `.wasm` / `.data` into a folder to serve: the page becomes `index.html`, each file gets `.gz` (and `.br` with `brotli`; `--no-compressed` makes neither), `manifest.json` is `{game, threads, files, [commits], [editor]}`; also `third-party-notices.txt`, `manifest.webmanifest` and `icons/` ("The web app file"). Files an earlier run left that the manifest no longer lists are deleted, so the output folder must not be, hold or sit in the build folder (`PackageError`). `<app>.streamed/` of the build becomes `streamed/` ("Streamed folders"), written anew on each run |
| `streamed_split.py` | Run by the web build: copies the files of the `streamed/` folders into `<bin>/<app>.streamed/` and writes their index ("Streamed folders") |
| `serve.py` | The static server of the Railway service. **One file that imports nothing of this repository** (the image copies only it; a test checks it). Settings from options and the environment (`PORT`, `COOP_COEP`, `BASIC_AUTH_*`, the sign-in of `ACCESS.md`, `MATCH_*`): "The headers of `serve.py`, and why", "Match logs" |
| `build_and_deploy.py` | The one command of a deploy: build the preset, `package.py` (with the app's `web/app.json`), and with `--deploy` the staging and `railway up`, or the upload of a site page: `DEPLOY.md` |
| `shader_cook.py` | The cook of the shaders a page takes: the release preset of this OS configures and builds `<App>Cook`, and the folder `build/<preset>/cooked/<App>` goes to the page's configure as `-DENGINE_WEB_SHADER_DIR=`. `build_and_deploy.py`, `web_target.py` and `tools/export/export.py` call it; `--shader-dir <folder>` leaves the cook out (the folder is made absolute and checked: `check_cooked`). `<App>` is the `app` of `web/targets.json`, which has to be the name of its desktop target too |
| `web_target.py` | The commands of the jobs `web`, `preview`, `publish-workplace`, `publish-web` of pipeline `demo` (`pipelines.toml`), or a hand run: builds this folder as it is into `build/web-target/<name>.tar`; `--publish-file` sends exactly that tar behind the test gate: `DEPLOY.md` |
| `site_upload.py` | The upload of a package to a site page, of an APK or of a macOS app zip to an app page through the Google Drive: `bagi-ci drive put`, then a JSON POST (`DEPLOY.md`). The token goes into one header and into no message; only the POST is retried (502/503/504 or a broken connection, about 2 minutes), never `put`. `upload_put` is the old PUT, kept until the site drops it |
| `web_app.py` | A packaged web Debug page started like an app executable (`BAGI_WEB_DIST`): control bridge plus headless Chromium or WebKit, so the control tools drive a browser app (`.claude/rules/control-web-link.md`) |
| `web_frames.py` | CPU and GPU time per frame of a packaged release page on the real GPU: `python3 tools/web/web_frames.py --dist dist` opens it at 1920 x 1080, ratio 1, in Playwright's Chromium (new headless; `--headed`, `--browser-channel chrome` where that has no GPU), has the page print its `FrameReport` (`?frame-report=N`) and prints one JSON object with p50 and p95 of `cpuMs`, `gpuMs`, `frameMs` and draw calls, `backend` (the renderer that started, `webgpu` or `webgl2`: a page that could have fallen back is compared only by it; `--query webgpu=0` asks for WebGL 2), the renderer string and the machine's load. `frameMs` follows the display unless `--uncapped`, which also keeps the GPU at one clock and, on WebGL 2, puts the wait for it into `cpuMs` (WebGPU does not wait, so its uncapped `frameMs` is no throughput). Exit 77 without Playwright, a browser or a GPU |
| `wasm_size/` | What takes the size of a `.wasm` by section, namespace, class and function: `wasm_size/wasm_size.py tree`, `report`, `compare`, `size`. Own `CLAUDE.md`; its tests are pytest |
| `Dockerfile` | `python:3.12-slim` with `serve.py` and `dist/`, no isolation switch (the default decides), user `nobody`. Railway settings are not here (`DEPLOY.md`) |
| `tests/web_smoke.py`, `tests/web_gl_tests.py` | The browser smoke, and the gtest pages of the WebGL 2 and WebGPU renderers, in a headless browser (`tests/CLAUDE.md`) |

## The package

- The four files are the same for both configurations: emcc 4.0.23 writes no `<app>.worker.js`.
- `.data` holds `config/` and `assets/` of the engine, the app and the web overlay, plus the app's `web/config/`. It is packed at **link time**: every content file is in `LINK_DEPENDS`, and a sorted list per folder in a stamp under `web-content/`, so an edited file relinks by its time and an added or deleted one by the stamp.
- **Shaders come from a desktop cook.** The page has no `slangc`, so `config/shaders` holds the `.shaderbin` files of `-DENGINE_WEB_SHADER_DIR=<desktop build>/cooked/<App>` (or of `ENGINE_WEB_COOKED_DIR`) and the descriptors, and no `.slang` source; a configure with neither variable stops (`cmake/BagiWeb.cmake`).
- **`-O2` stays the default** (`BE_WEB_OPTIMIZATION`): `-Oz` saves a little download and costs run time.
- **The page needs WebAssembly SIMD** (Chrome 91, Firefox 89, Safari 16.4): Box2D's solver is SIMD in every page.
- A Debug `.wasm` is tens of MB; brotli 11 takes minutes on it, so package it with a Python without `brotli`.
- A page that sends telemetry, packaged with `--commit`, has `<App>.html.symbols` kept on this machine and never packaged (`tools/telemetry/CLAUDE.md`, "Symbols").

## Streamed folders

`config/streamed/` and `assets/streamed/` of the engine's and the app's content roots are **not** in `.data`: what only a piece of a `WorldStreamingComponent` needs goes there, and the page fetches it then. The place declares it, because nothing can tell from the content what a script or app code names by text. Desktop, phone and editor pages have every file, so only a web page without the editor tells a mistake. A web overlay's `streamed/` and a packed project folder are preloaded whole.

- **The build** (`streamed_split.py`, a custom command of `cmake/BagiWeb.cmake`) publishes `<bin>/<app>.streamed/<layer>/...` and preloads its `index.xml` at `/bagi/streamed/index.xml`. It **fails** when the `SceneConfig.xml` the page reads, or a node file it nests, names a streamed node file or an `assets/streamed/` path: the scene would load without it.
- **The index**, `<streamed>` with two kinds of elements:
  - `<file path="assets/streamed/a.png" root="/bagi/app" url="streamed/app/assets/streamed/a.png" size="12"/>` for each file: `path` is the virtual path with the extension of the shipped file (`.bin` of a cooked config), `root` the virtual root of the highest layer that has it, `url` relative to the page and percent-encoded.
  - `<node ref="streamed/road"><file path="config/streamed/road.xml"/>...</node>` for each node file, preloaded or not, that needs streamed ones: its own file when streamed and every one it nests, at any depth. Assets are not listed per node: the running engine asks for those from what nodes and resources name.
- **The page** (`web/streamed.js`, `Module.bagiStreamed`, asked by `BECore/FileSystem/RemoteContent`): `fetch` with same-origin credentials, a bounded number at once in the order asked, a time limit per try and a few tries; an answer that is not OK or not of the listed size is a failure. A file goes into the page's file system as the fetched bytes, with no second copy.

## The headers of `serve.py`, and why

| Rule | Why |
|------|-----|
| `Content-Type` from a table in the file, the file's type also for a compressed copy | A wasm streams only as `application/wasm`; `mimetypes` reads the Windows registry and has said `text/plain` for `.js` |
| `name.br`, then `name.gz` by `Accept-Encoding`, with `Vary`; the variants are never served as files | The wasm and the package are the large downloads |
| `Cache-Control: no-cache` plus `ETag`, 304 on `If-None-Match` | The names are **not hashed**: with `max-age` a browser ran an old `.wasm` beside a new page. Hashed names would need `package.py` and the loader to rewrite every reference |
| `GET /healthz` -> 200 `ok` | Railway's health check |
| Access: open, Basic (both `BASIC_AUTH_USER` and `BASIC_AUTH_PASSWORD`, else no start) or sign-in (`ACCESS.md`); everything but `/healthz` is behind it; no secret is printed | Railway puts no password on a service; secrets are service variables, never files, so every service gets the same image |
| `..`, encoded separators, backslash, NUL, a link out of the root -> 404 | The path is checked in segments before the file system is touched |
| Only `GET` / `HEAD` (else 405, connection closed); `Server: BagiWebServe` | No Python version on the wire |
| COOP `same-origin` + COEP `require-corp` on every answer. Decided by the switch, then `COOP_COEP`, then `threads` of `manifest.json`, then **on**; the start line prints the decision | A pthread wasm needs `SharedArrayBuffer`, which only an isolated page gets. The single-thread build is served without them, so it runs on a host that cannot send them. Unknown means on: a missing header costs an app that does not start |
| A file is closed before the write that completes its answer (`StaticHandler.send_content`) | Windows refuses to remove or replace an open file, and whoever holds the whole answer may do either at once |

## The editor page

A page with the editor (preset `web-editor`, packaged into `build/web-editor-dist`, never `dist/`) can change everything. The link writes `<app>.editor`, which `package.py` turns into `"editor": true`; it refuses a folder whose manifest says the other kind. For the server a root is an editor page also by the `.editor` marker alone and when its `manifest.json` cannot be read (`serve.manifest_editor`). **One rule** (`serve.editor_door`): Basic, or sign-in with `SIGNIN_ALLOW`; `serve.py` does not start an editor root without it except on loopback with no `RAILWAY_*` marker, and `--deploy` checks the service's variables first (`DEPLOY.md`, "The editor page"). Nothing of that answer is printed: it holds secrets.

## Match logs (`/matches/`)

Off unless `MATCH_STORE` names a folder. A page posts a match log to its own server piece by piece (`WebPostStart` / `WebPostPoll`, `src/Modules/SDL/CLAUDE.md`, over `window.bagiWebPost`), with the page's credentials; who may post, read and delete follows the access of the service (`ACCESS.md` for sign-in and `MATCH_COLLECT_TOKEN`).

| Request | Answers |
|---------|---------|
| `POST /matches/<id>/<index>` | 200 stored, or the same bytes again; 409 other bytes for a stored piece; 400 bad path or body; 411, 413 (> 1 MiB, before reading), 429 (rate), 507 (cap or disk) |
| `GET /matches/` | `{"matches": [{"id", "pieces"}]}` |
| `GET /matches/<id>/<index>.jsonl` | the piece (`application/x-ndjson`, `no-store`) |
| `DELETE /matches/<id>` | 200, 404, 400 |

- `<id>` is 32 lower-case hex, `<index>` decimal without leading zeros; the file name is built from the validated parts only.
- A piece is UTF-8 JSON lines. Piece 0 starts with `{"event":"start","version":N}`, `N` inside `MATCH_LOG_VERSIONS`: **the game owns the format**, so the range is a setting, and without it every first piece is refused.
- **Why pieces and 409:** a closed tab loses only the last piece, and a piece is never changed. A retry sends the same bytes and gets 200; other bytes are a bug or a forgery. One lock serialises writes, which go through a temp file and `os.replace`.
- Limits: 60 posts an hour per address (the socket peer, or with `MATCH_FORWARDED_FOR=1` the last `X-Forwarded-For` entry, which Railway's edge is expected to append: **not checked**); `MATCH_STORE_MAX_MB` for all pieces; matches older than `MATCH_RETENTION_SECONDS` (90 days) are swept hourly.
- Only the bytes are stored: no address, agent or time; the access log skips `/matches/`. A folder that cannot be written stops the server.

**Railway volume (the owner's step).** `railway volume --service <name> add --mount-path /data`, then `MATCH_STORE=/data/matches`, `MATCH_LOG_VERSIONS`, `MATCH_FORWARDED_FOR=1`. The volume is root-owned and the image runs as `nobody`, so the first start stops; `RAILWAY_RUN_UID=0` is Railway's remedy, **not checked** here, and it widens what a hole in `serve.py` could do.

## The web app file

`<source>/web/app.json` belongs to the app (the engine has none). Optional keys: `name`, `short_name`, `orientation` (`any`, `landscape`, `portrait`), `background_color`, `theme_color`, `icons` (PNG paths relative to the file, none outside its folder). Without icons `package.py` makes flat 192 and 512 PNGs, because Chrome does not install a page without icons. The page links the manifest with `crossorigin="use-credentials"`: behind Basic a request without credentials gets 401.

## The page and the isolation

**Threaded is the default, and the headers follow it** through `threads` of `manifest.json`, not a guess from file names. The shell cannot know its build, so `be_web_generate_shell` writes a copy of `web/shell.html` with `@BAGI_WEB_THREADS@` into the build folder. The threaded copy tests `crossOriginIsolated` and `SharedArrayBuffer` and, when either is missing, names the two headers (and a secure context when that is the cause) instead of starting the module, whose own error is cryptic.

Other messages of the shell: "WebGL 2 is not available"; "could not be loaded" / "stopped" (`onAbort`, page errors and `unhandledrejection`, because emcc's package loader is an async function nobody awaits); "The app has ended" after Quit (emsdk 4.0.23 calls `Module.onExit` with no status).

**Fullscreen and the home-screen app.** The page names no app; it links `manifest.webmanifest`, the touch icon and the app meta tags. A fullscreen button shows when the API exists and the page is not installed; on a coarse pointer the first touch asks for fullscreen once (`?fullscreen=0` turns it off), then locks the manifest's `orientation`. No API, a refusal or an installed app never stop the app: the code runs after the WebGL test in a `try`, every promise handled, or `unhandledrejection` would show "could not be loaded".

## Problem reports

"Report a problem" of the page (`<script id="bagi-web-report">` of `web/shell.html`, `window.bagiWebReport`) is for a host that takes reports; this is the contract the host implements. No host of the engine does (`serve.py` has no endpoint).

- **The offer.** The page sends `HEAD` to its own address (`location.pathname`, not stored, same-origin credentials, no redirect followed). It offers only on a 2xx answer with `X-Bagi-Report: 1`; a host that takes no reports does nothing. A header on the page, not a probe of the endpoint: a 404 is a console error on every other page, which the smoke's check (4) fails on, and the manifest cannot say it, one tar goes to every channel.
- **The report.** `POST report`, relative to the page's folder (`/workplace/report`), `Content-Type: application/json`, same-origin credentials, at most 16384 bytes of UTF-8: `{"version": 1, "text", "commits": {"engine"?, "game"?}, "browser", "log": []}`. `text` is not empty, at most 2000 UTF-16 units; `commits` are the lower-case hex ones of the page's `manifest.json`, read when the page loaded; `browser` is the user agent, at most 300; `log` is oldest first, at most 200 lines of at most 500 units, the oldest dropped until the body fits. No e-mail, address of the page or query.
- **The answers** (as `docs/builds.md` of the site, "server calls"): 2xx taken, with an optional JSON `{"id"}`; 401 with `signIn` in the body and in `X-Sign-In`; 403 with `account` in the body (not approved) or without it (origin); 413 too large; 429 too often; anything else, a redirect too, is "not sent". The page follows only an address that is a path of its own origin.
- **The host's side.** It takes a report only from an approved account and from its own origin, keeps no e-mail, and treats `text` and `log` as untrusted data.
- **The kept lines** are the page's console calls, uncaught errors (not the harmless ResizeObserver one) and unhandled rejections from the start, on every page, in memory: the host's answer comes after the lines a failed start needs. A `token=` value is replaced in them. Only an armed crash script copies them to the storage (`web/CLAUDE.md`), and one armed during the load only those logged since: the earlier ones predate the consent. The form sends them all.

A report stays apart from the telemetry channel (`src/Modules/BECore/Telemetry/CLAUDE.md`): it works over a dead app, is offered only where the host takes reports and goes when the player sends it.

## Saves and deploying

`/bagi/saves` lives in IndexedDB through `web/saves.js` (`web/CLAUDE.md`). Deploys, targets, the test gate and what stays the owner's: `DEPLOY.md`; the tests and the loop deploy nothing.

## Tests

`python -m unittest discover tools/web/tests` from the engine root (in an app from `engine/`; pytest runs them too); in the engine the default `ctest` preset runs them as `BagiWebToolsScript`. Servers start on port 0; `ServerTestCase` joins the request threads of its server before the temp folder goes, so each case closes its connections; deploy tests hand a fake runner to `build_and_deploy.run`, so no `railway`, `docker`, `cmake` or emsdk runs; the cases that need cmake, ninja, node or a browser skip when those are missing. `docker build` of the staging is a manual check.
