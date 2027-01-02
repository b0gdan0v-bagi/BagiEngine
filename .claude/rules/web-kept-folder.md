---
paths:
  - "web/kept_folder.js"
  - "web/saves.js"
  - "web/edits.js"
  - "tools/web/tests/test_saves_js.py"
  - "src/Modules/BECore/Save/SaveStorage.*"
---

# The folders of a page that IndexedDB keeps

## `kept_folder.js`

One factory, `bagiKeptFolder.create({label, runDependencyId, folderName, exclusive})`, for every folder of the page that IndexedDB keeps: `saves.js` (`exclusive`) and `edits.js`. It is plain top-level code, not a module: the one name `bagiKeptFolder` is what the next `--pre-js` file reads (`cmake/BagiWeb.cmake` links it before them, `check_bagi_web.cmake` checks the order), and it is `null` in a pthread worker and without a `window`, where its users do nothing. It names no folder: the user passes the directory to `begin(directory)`, which may run in a `preRun` function or later from an asynchronous step that holds a run dependency of its own.

**Why IDBFS:** it is Emscripten's own IndexedDB-backed file system, so `SaveGameService` needs no web branch: it goes through the file layer like on every platform. It copies the whole folder between memory and IndexedDB by timestamp (`FS.syncfs`), which suits a handful of small files, not a large data set. The database is named after the mount point.

**The rules of the script:**

- **Load before the start.** `begin` makes the folder, mounts IDBFS, holds the start with `addRunDependency` and runs `FS.syncfs(true)` (an exclusive folder asks for its lock first); `main()` runs after the answer, so the app's first `Initialize` sees the stored files. Any failure (no `indexedDB`, refused or blocked, a read error, no `FS`/`IDBFS` in the build) or **no answer within `kLoadTimeoutMs`** releases the start with the plain in-memory folder: the state is `"memory"`, the files are gone at reload, the start is never stopped. After the time-out a late answer is ignored and the mount is never written again (a late load would overwrite what the app wrote meanwhile; the files a late load already restored stay). `beginInMemory(directory, reason)` is the plain folder without ever asking IndexedDB, for a user that cannot name its database.
- **The object:** `state` (`"persistent"` or `"memory"`; `"memory"` until the load is answered), `heldByAnotherTab`, `markDirty()`, `flush(callback)` (`callback(null)` or `callback(message)`), `settled` and `whenSettled(callback)` (the first load is over; the callback gets the state, once, also when it was over already), `directory`, and `addPreRun` (appends to `Module.preRun`, which is an array, a function or absent).
- **Writes:** `markDirty()` is a debounce (`kFlushDelayMs`) with an upper bound (`kFlushMaxWaitMs`) from the first call of a burst; one `FS.syncfs(false)` at a time, **and no two folders of the page sync together** (every sync, a load too, waits for the one before it in a queue the factory shares: `FS.syncfs` walks every IDBFS mount, and Emscripten logs `2 FS.syncfs operations in flight` as an error line when two overlap, which the smoke's check (4) fails on; a load that timed out while it waited is never started), a change during it makes exactly one more after it; a failed sync (quota, closed database) is reported once with `console.warn` (until one succeeds) and tried again by the next `markDirty()` or a flush. `pagehide` and `visibilitychange` to `hidden` flush at once, best effort: IDBFS needs several asynchronous steps, and in headless Chrome a write followed at once by a navigation away did not reach IndexedDB (the debounced flush did), so a write made in the last `kFlushDelayMs` before the tab closes can be lost. A sync that never answers blocks the later ones, of the other folder too (that folder then times out into `"memory"`).
- **Main thread only:** the build has no `PROXY_TO_PTHREAD`, so the app and the mount are on the main thread.

## The lock of an exclusive folder

`IDBFS` writes the whole folder and deletes the stored files the folder lacks, so a second tab, whose copy is as old as its start, would undo the first one's saves. With `exclusive` one tab of an origin writes: it takes a Web Lock named after the folder's path (per origin, like the database) before the first load and keeps it as long as the page lives.

- **A tab without the lock** loads the stored files, then has `state` `"memory"` and `heldByAnotherTab`, with one `console.warn`: `markDirty()` does nothing, `flush` reports an error, nothing is written when it is left. It stays so until a reload, also after the owner closes: its copy is stale by then.
- **A taken lock is waited for** (`kLockWaitMs`), because a reload can ask before the old document's lock is gone and would call the only tab a second one. A grant after that is given back at once, so that the next tab can write. A browser without `AbortController` does not wait.
- **A page that cannot learn the answer** (no `navigator.locks`, as over plain http; the request throws, rejects or is silent for `kLockAnswerTimeoutMs`) writes as if there were no lock: losing every save is worse than the rare second tab. A "taken" that comes after that stops the writes.
- **The other folder's write.** `FS.syncfs` walks every mount, so an exclusive folder is mounted with a type of its own that hands a write to `IDBFS` only while this page may write. That also covers a folder whose load timed out: its empty copy would delete the stored files.
- **Back/forward cache.** A browser may release the locks of a page it keeps there. The owner also holds a marker lock that only it asks for; on a `pageshow` from the cache nothing is written until `locks.query()` answers, and without the marker in it (also when `query` is missing or fails) the page is treated as a tab without the lock.

## `saves.js`

`/bagi/saves` on `kept_folder.js`: `Module.bagiSaves` is the contract with C++ and with the smoke: `state`, `heldByAnotherTab`, `markDirty()`, `flush(callback)`, as above. A module linked without `saves.js` has no such object and reads as not remembered. The directory is `kWebSaveDirectory` of `SaveStorage.h` (a test keeps the two equal).

**Limits:**

- The quota is the browser's (per site); clearing the site data clears the saves; a private window or a browser that refuses IndexedDB (Firefox private mode) gives `"memory"`; Safari may evict the data of a site not visited for a week.
- A tab sees the other's writes only after a reload. Where the page has no locks, two tabs both write and the last flush wins.
- Two apps of one origin share the folder's database, and so its lock: only one of them writes while both are open.
- The lock and the back/forward cache are not tried in Safari or Firefox.
- The edit layer (`edits.js`) takes **no** lock: two tabs of one editor page both write it, as `web/CLAUDE.md`, "`edits.js`", says.

`tools/web/tests/test_saves_js.py` runs both files under node with a fake `FS`, locks and timers (the rules above are its cases); the real reload round trip is check (8) of the browser smoke.
