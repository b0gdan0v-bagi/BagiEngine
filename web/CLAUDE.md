# The web files of the engine

The files the browser build links or packs in (`cmake/BagiWeb.cmake`), and `licenses/`; they name no game. `config/` is the web overlay of the content (`BAGI_WEB_ROOT`); a game's own goes over it ("A game's overlay"). `targets.json` is not linked or packed: the engine's own named deploy targets (`tools/web/DEPLOY.md`, "Targets"), the one file here that names an executable. The tools that package and serve the page are in `tools/web/CLAUDE.md`.

**Run mode.** The overlay's `ApplicationConfig.xml` replaces every game's `config/` file and says `mode="Game"`. A page built with the editor (preset `web-editor`) uses the same overlay and adds `--editor` to its arguments (`src/main.cpp`): a page has no command line, and a second overlay would replace a game's file twice. Its `LoggerConfig.xml` replaces a game's `config/` one too, so it carries the `LogHistorySink` the editor's Console reads.

**A game's overlay.** A file of `<game root>/web/config/` goes into that game's page over the engine's `web/config/` and over its own `config/`; no other platform reads it. As in every layer it replaces the whole file, so a copy keeps what the engine's says: an `ApplicationConfig.xml` keeps `type`, `renderer="WebGlRendererBackend"` (the engine's WebGL 2 renderer; a copy that still names `SDLRendererBackend` draws 2D alone), `path` and `mode="Game"` and adds what the page needs (`clearColor`, `framePacing`); a `LoggerConfig.xml` keeps the `LogHistorySink`, or the Console of the editor page stays empty. Only `config/` is packed: `web/` also holds `app.json`, icons and node files, which a page must not carry. The layer stays XML in a page with cooked content.

**Control API.** A page cannot listen on a port, so a Debug page (`web-debug`, `web-editor`) dials `tools/control/bagi_bridge.py` on the same machine when its address asks for it: `?controlToken=<token>` (the bridge prints it; without it nothing is dialled), `control=<port or loopback ws:// address>` when the bridge is not on its default port, `controlClock=manual` for the manual clock. Clients then talk to the bridge as to a desktop game. A release page has no such code. Protocol, security and limits: `.claude/rules/control-web-link.md`.

| File | What it is |
|------|------------|
| `shell.html` | The page around the wasm (`--shell-file`): canvas, WebGL test, loading bar, error messages, fullscreen, `window.bagiWebPost` (the page of the match upload) |
| `licenses/` | Copies of the licence texts of the Emscripten SDK for a page's third-party notices (`README.md` inside); not packed into a page |
| `kept_folder.js` | The machinery that keeps a folder of the page in IndexedDB (`--pre-js`, first of the scripts that use it): "`kept_folder.js`" |
| `saves.js` | The persistent save folder (`--pre-js`, with `-lidbfs.js`): `/bagi/saves` kept in the site's IndexedDB. The C++ side is `src/Modules/BECore/Save/SaveStorage.*` (`Save/CLAUDE.md`, "In the browser") |

## `kept_folder.js`

One factory, `bagiKeptFolder.create({label, runDependencyId, folderName})`, for every folder of the page that IndexedDB keeps; `saves.js` is its first user. It is plain top-level code, not a module: the one name `bagiKeptFolder` is what the next `--pre-js` file reads (`cmake/BagiWeb.cmake` links it before them, `check_bagi_web.cmake` checks the order), and it is `null` in a pthread worker and without a `window`, where its users do nothing. It names no folder: the user passes the directory to `begin(directory)`, which may run in a `preRun` function or later from an asynchronous step that holds a run dependency of its own.

**Why IDBFS:** it is Emscripten's own IndexedDB-backed file system, so `SaveGameService` needs no web branch: it goes through the file layer like on every platform. It copies the whole folder between memory and IndexedDB by timestamp (`FS.syncfs`), which suits a handful of small files, not a large data set. The database is named after the mount point.

**The rules of the script:**

- **Load before the start.** `begin` makes the folder, mounts IDBFS, holds the start with `addRunDependency` and runs `FS.syncfs(true)`; `main()` runs after the answer, so the game's first `Initialize` sees the stored files. Any failure (no `indexedDB`, refused or blocked, a read error, no `FS`/`IDBFS` in the build) or **no answer within `kLoadTimeoutMs`** releases the start with the plain in-memory folder: the state is `"memory"`, the files are gone at reload, the start is never stopped. After the time-out a late answer is ignored and the mount is never written again (a late load would overwrite what the game wrote meanwhile; the files a late load already restored stay). `beginInMemory(directory, reason)` is the plain folder without ever asking IndexedDB, for a user that cannot name its database.
- **The object:** `state` (`"persistent"` or `"memory"`; `"memory"` until the load is answered), `markDirty()`, `flush(callback)` (`callback(null)` or `callback(message)`), `settled` and `whenSettled(callback)` (the first load is over; the callback gets the state, once, also when it was over already), `directory`, and `addPreRun` (appends to `Module.preRun`, which is an array, a function or absent).
- **Writes:** `markDirty()` is a debounce (`kFlushDelayMs`) with an upper bound (`kFlushMaxWaitMs`) from the first call of a burst; one `FS.syncfs(false)` at a time, a change during it makes exactly one more after it; a failed sync (quota, closed database) is reported once with `console.warn` (until one succeeds) and tried again by the next `markDirty()` or a flush. `pagehide` and `visibilitychange` to `hidden` flush at once, best effort: IDBFS needs several asynchronous steps, and in headless Chrome a write followed at once by a navigation away did not reach IndexedDB (the debounced flush did), so a write made in the last `kFlushDelayMs` before the tab closes can be lost. A sync that never answers blocks the later ones.
- **Main thread only:** the build has no `PROXY_TO_PTHREAD`, so the game and the mount are on the main thread.

## `saves.js`

`/bagi/saves` on `kept_folder.js`: `Module.bagiSaves` is the contract with C++ and with the smoke: `state`, `markDirty()`, `flush(callback)`, as above. A module linked without `saves.js` has no such object and reads as not remembered. The directory is `kWebSaveDirectory` of `SaveStorage.h` (a test keeps the two equal).

**Limits:** the quota is the browser's (per site); clearing the site data clears the saves; a private window or a browser that refuses IndexedDB (Firefox private mode) gives `"memory"`; Safari may evict the data of a site not visited for a week; two tabs of one origin share the database, the last flush wins and a tab sees the other's writes only after a reload.

`tools/web/tests/test_saves_js.py` runs both files under node with a fake `FS` and timers (the rules above are its cases); the real reload round trip is check (8) of the browser smoke.
