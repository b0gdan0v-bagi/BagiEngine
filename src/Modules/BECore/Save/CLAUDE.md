# Save Module Guidelines

## Overview

`SaveGameService` (`Save/SaveGame.{h,cpp}`) keeps save games as **slots**: one file `<slot>.save` per slot in a folder that the service mounts in the `FileSystem` as `saves`. A plain class, **no `CoreManager` getter yet**: the caller passes the folder to `Initialize(directory)` and the file system the folder is mounted in to the constructor. Main thread; lookups may overlap `Initialize`.

Two layers in one class:

1. **Slot files**: `WriteSlot` / `ReadSlot` / `Exists` / `Delete` / `List` move bytes in and out of a slot.
2. **The envelope**: `Save` / `Load` / `Peek` write and read a reflected state inside a file that also says which app wrote it and in which version of its schema.

## Files

| File | Holds |
|------|-------|
| `SaveGame.h` | `SaveGameService`, `SaveSchema {game, version, minVersion}`, `SaveInfo {game, version}`, `SaveErrorKind` (`CORE_ENUM`), `SaveError {kind, detail}`, the constants `kSaveMountPoint`, `SaveMount::point` (the `PoolString` the service mounts), `kSaveExtension`, `kSaveTempExtension`, `kMaxSlotNameLength`; the thin templates `Save(slot, schema, const State&)` and `Load(slot, schema, State&)` |
| `SaveStorage.{h,cpp}` | `kWebSaveDirectory`, `SaveStorageState` (`CORE_ENUM`), `PersistentSaveDirectory()`, `GetSaveStorageState()`, `IsSaveStorageHeldByAnotherTab()`, `NotifySaveChanged()`, `SetSaveChangedHandler()` (test seam): the browser's side of the folder, see "In the browser" |
| `SaveGame.cpp` | the implementation (the non-template `Save` / `Load` / `Peek` take `FunctionRef` callbacks, so the binary serializer stays out of the header) |
| `ScriptStore.{h,cpp}` | `ScriptStore`, `ScriptStoreLimits`, `ScriptStoreRefusal` (`CORE_ENUM`), `ScriptStoreValue`, `ScriptStoreLocation`, `ResolveScriptStoreLocation()`: the values scripts keep, see "The script store" |

Tests: `tests/BECore/Save/SaveStorageTest.cpp` (the notifications, with a fake handler), `tests/BECore/Save/SaveGameFilesTest.cpp` (slot files; a local `FileSystem` on a `TestTempDirectory`, no global services) and `tests/BECore/Save/SaveGameTest.{h,cpp}` (the envelope; `SaveGameTest.h` holds the reflected test states, its `.gen.hpp` is included in the `.cpp` only). The script store: `tests/BECore/ScriptStoreTest.cpp`.

## Slot files

- **Folder and mount.** `Initialize(directory)` creates the folder (with its parents) and mounts it as `saves`; a second call unmounts the first folder and mounts the new one, so reads come from the new folder. **The service owns the mount point `saves`**: `Initialize` drops whatever else was mounted under that name, so nothing else should mount it. It returns false when the path is a file or the folder cannot be made, and then changes nothing. Before a successful `Initialize` every call answers `SaveErrorKind::NotInitialized` (the calls that return a plain value: false or an empty list).
- **Reads go through the virtual path** `saves/<slot>.save` (`FileSystem::ResolvePath`); a file that `ResolvePath` finds elsewhere (it falls back to the content roots and the working directory) is not a save: the resolved file must be in the save folder. **Writes land in the mounted folder** (`FileSystem` has no write API).
- **Slot names** are 1 to 64 characters of `[A-Za-z0-9_-]` (`IsValidSlotName`): no dot, slash or space, so a name cannot leave the folder. A Windows device name (`nul`, `com1`; `PathIsDeviceName`) is refused on every platform, because a save may travel there. Every call refuses a bad name with `InvalidSlotName` (`Exists` and `Delete` answer false). Names are case-insensitive where the file system is (Windows, a default macOS volume): `Save` and `save` are one slot there, and `List()` returns the case that is on disk.
- **Writes are atomic.** `WriteSlot` is the file layer's `WriteFileAtomically` (`File/CLAUDE.md`): `<slot>.save.tmp` is written, synced to the disk (unless the caller asks otherwise, next bullet) and renamed over `<slot>.save`; `kSaveTempExtension` is the layer's `kAtomicTempSuffix`. On any failure the old save stays and the temporary file is removed. `List()` ignores a leftover `.tmp` file, files in subfolders and names that are not slot names; it is sorted by name.
- **The folder `telemetry` of an app's save folder is the engine's** (`Telemetry/CLAUDE.md`); `List()` does not show it.
- **Durability.** `WriteSlot` and both `Save` take a `WriteDurability`. By default (`Synced`) a power loss leaves the old save or the whole new one. `Flushed` skips the disk sync, for an app that saves so often (every move) that the wait would stall frames: the save survives a crash or a kill of the process, but after a power loss or a kernel crash the slot may be old, new or damaged, even if a `Synced` save was there before. Such an app also keeps a `Synced` copy in a slot of another name and loads it when the first is refused.
- **Fuzzed.** The slot file goes through `FuzzSaveEnvelope` (`tests/Fuzz/CLAUDE.md`): a damaged file is a `SaveError` with a `detail`, never a read past the end.
- **Size.** A save file over `ReaderLimits::kMaxBinaryStreamBytes` (16 MiB, the limit of `BinaryDeserializer`; a real save is about 1 KB) is `ReadFailed` before it is allocated (`ReadFileBytes` with that limit; the error `detail` is the layer's sentence naming the path), and `WriteSlot` refuses bytes over it (`WriteFailed`, the old save stays): a save the reader would refuse is not written. `Save` also refuses a state past any other limit of the reader (`BinarySerializer::GetLimitError`) as `WriteFailed`, and the old save stays; `WriteSlot` takes raw bytes and checks their size only.
- **Errors** are `std::expected<..., SaveError>`; `detail` is a sentence for the log, never empty. `NotFound` is a slot without a file, `ReadFailed` a file that exists and cannot be read (a folder in its place, for one), `WriteFailed` a refused write. `Corrupt`, `WrongGame`, `VersionTooNew` and `VersionTooOld` are for the contents of a file and come from the envelope layer.

## The envelope

A file is a stream of `BinarySerializer` (`Reflection/BinaryFormat.h`) with one root object:

```
save
├── game     string   the id of the app ("<App>")
├── version  u32      the version of the app's state schema when it was written
└── state    object   filled by the app's reflected Serialize()
```

`SaveSchema` is what the app says about itself: `game`, `version` (written now) and `minVersion` (the oldest it still reads). `SaveInfo` is what a file says: `game`, `version`.

**Two version layers.** `BinaryFormat::CurrentVersion` is the container layout (header, tags, sizes): it belongs to the engine and changes only with the byte layout. `version` in the envelope is the app's schema and belongs to the app. They are independent; the second does not touch the first. `CurrentVersion` is 3 (a name table and a pool section; 2 had one string table, 1 names inline): files of versions 1 and 2 are read for good, and a version 3 file is refused by an engine that only knows version 2, so an app rolled back to an older engine loses the saves written after the update. A save holds the hashes of its `PoolString` texts but never trusts one: it is read through `LoadFromBuffer` / `LoadFromView`, which hash every text again (never `LoadContentFile`, the loader of the engine's own cooked files), so a stale hash or a damaged section cannot put a text under the wrong key in the pool. The "stream is valid" step of `Load` is the same for every version.

**`Load` checks in this order**, and calls the reader only when all pass: the stream is valid (`LoadFromView` over the bytes it holds validates it whole; else `Corrupt` with the deserializer's first error as `detail`); there is an object `save` with a readable `game` and `version` (else `Corrupt`); `game` equals `schema.game` (else `WrongGame`); `version <= schema.version` (else `VersionTooNew`); `version >= schema.minVersion` (else `VersionTooOld`); the object `state` exists (else `Corrupt`). After the reader, any error the deserializer recorded (a missing entry read with `Read`, a field of another type) is `Corrupt`. `Save` and `Load` refuse a bad slot name or an uninitialized service before they call the callbacks. `Peek` reads only `game` and `version` (no schema, no `state`): for a list of saves in a load menu.

**Where the bytes are.** `ReadSlot` is the copying form (an owning `Vector`, for a caller that keeps the bytes). `Load` and `Peek` read the slot with `ReadFileBytesScratch` into a `ScratchScope` of the call and load it with `LoadFromView`: the view and `readState` live inside that scope, so no `co_await` may be added to them. A slot over `kMaxScratchSaveBytes` (the config's bound: a scratch chunk stays allocated after the scope) is read to the heap by the same helper; both paths keep the `kMaxBinaryStreamBytes` limit and the `ReadFailed` / `NotFound` answers of `ReadSlot`.

**What a failed `Load` leaves.** A failure before the reader (every kind but `Corrupt` from the state itself) leaves the target untouched. A `Corrupt` from the reader may leave the state partly filled, so an app with something to protect loads into a temporary object and applies it after a success (the loader of an app does).

**Version policy.** Added fields need no version: storage is name-keyed, so a field missing from an old file keeps the default of the new type. Raise `version` when the meaning of existing data changes or a field is removed, and raise `minVersion` when the old shape can no longer be read. An older but accepted file loads and `Load` returns its version in `SaveInfo`, so the app can fix the data up after the load (`if (info->version < 2) { state.lives = 3; }`). A newer file is refused rather than guessed at.

## In the browser

An app calls `SaveGameService::Initialize(PersistentSaveDirectory())`: the path is `kWebSaveDirectory` (`/bagi/saves`) in a browser build and **empty elsewhere** (an app that gets an empty path keeps its own real folder; desktop is unchanged). The service mounts it as `saves` like any folder. The page half is `web/saves.js` (`.claude/rules/web-kept-folder.md`): it mounts IndexedDB (IDBFS) on that path and loads it **before** `main()`, so the first `Initialize` already sees the files; if IndexedDB is refused or silent the folder stays plain memory.

- **`GetSaveStorageState()`** says what the page made of it: `Persistent`, `NotRemembered` (memory only: gone at reload; also a page without `saves.js`), `NotApplicable` (desktop). An app that wants to warn the player reads it after the start; the engine shows nothing.
- **One tab writes.** A second tab of the page loads the stored files and keeps nothing it writes there: slots, sound levels, script values and telemetry alike. It reads as `NotRemembered`, and `IsSaveStorageHeldByAnotherTab()` tells that reason from the others.
- **`NotifySaveChanged()`** is called by `WriteSlot` and `Delete` after a **success** only. In the browser it asks the page to flush the folder to IndexedDB soon (a debounced sync, also at once when the tab is hidden); it cannot run inside the write, the sync is a timer callback after it, so the rename of a save still holds. Elsewhere the default does nothing. An app that writes into the folder by other means calls it itself.
- **Main thread only** (asserted in the browser): the build has no `PROXY_TO_PTHREAD`, so the app and the mount are on the browser's main thread. A write from a worker thread is forwarded to it by the syscall layer and would reach the mount, but only the main thread is supported, like the rest of the service.
- **Where the data is:** the site's IndexedDB. Clearing the site data clears the saves; one origin's tabs share it (a tab does not see another's writes until reload; only in a browser without `navigator.locks` do two of them write, and the last flush wins); the quota is the browser's, a failed flush is logged once and retried by the next change. The slot limit (16 MiB) is the only limit the engine adds.

## What a consumer does with a refused save

The file is input nobody trusts: a player edits it, a disk damages it, an update changes the app. A consumer (the code that turns a `Load` into a live app) keeps these rules; the app's loader and its damage test are the model.

- **Load into a temporary, apply after a success.** The live state changes only when `Load` and the app's own checks have both passed, and the apply step cannot fail halfway: a refused save leaves the app exactly as it was.
- **One message, one log line, never a crash.** Every refusal is a `SaveError` whose `detail` is one short sentence; the app shows or logs it once and goes on. A check the consumer makes after `Load` (a board of 63 letters) is worded by the consumer as `Corrupt`, with its reason in the `detail`.
- **The app starts clean** (a new game, the menu) when there is nothing usable to load.
- **The damaged file is left alone** until the player chooses to save again, so a mistaken refusal (a save of a newer build, a rule too strict) loses nothing. A consumer does not delete or rewrite a file it refused.
- **A secret never reaches a message or a log**: a `detail` names the slot and the reason, not the contents. The engine caps the text it quotes from a file, in a reader error and in the app id of `WrongGame` (`ReaderLimits`).

## The script store

`ScriptStore` (`CoreManager::GetScriptStore()`) is what Luau's `bagi.store` keeps between launches: a bool, a finite number or a text under a name, within `ScriptStoreLimits`. A refused `Set` changes nothing. Main thread.

- **Its own `FileSystem`.** The `SaveGameService` inside takes the mount point `saves` of the file system it is given, so it never gets the global one: that would take away the folder of an app's own saves.
- **Two sides** (`ScriptStoreSide`) share nothing: the person's values, and the test values that a Play an agent starts reads and writes (`PlaySession`, `Edit/CLAUDE.md`), so such a Play never changes or deletes the person's file. The test side starts empty, not as a copy, and is kept like the other, in the slot `<slot>-test`. Every call but `Flush()` and `Clear(side)` acts on the side in use; `UseSide()` writes the side left and carries no value over, and before the first use asks for no location. A store with no file keeps both in memory.
- **A run an agent launched** (`--test-values`, which `AppSession.launch` passes) keeps to the test side from start to end (`KeepToTestSide`): in the Play run mode there is no `play` to ask for it, and nothing tells a person's Play from a click of the agent's. So a person who plays in such a window plays on the test values too.
- **Where** is asked at the first use (`ResolveScriptStoreLocation`). `Application` sets the resolver, since `--record` and `--replay` are not for `BECore` to know. With no resolver the store lives in memory, so the gtest executable writes nothing into the home folder.

  | Run | Folder of the file |
  |-----|--------------------|
  | `--record`, `--replay` | none, memory only: a replay starts as its record did. Only for the start flags: a `record_start` or `replay` of a running app (one whose `IsReplayable()` is true) uses the stored file, so it can start from other values than its record did |
  | browser | `PersistentSaveDirectory()` |
  | `--content-overlay=<dir>` | `<dir>/saves`, so a test run leaves the person's values alone |
  | else | `saves` in the person's folder (`PackageUserDirectory`): the player's when a project is open, so the editor and the player share it, else the program's |

  A project has a slot of its own, named by a hash of its canonical folder: two projects of one name share nothing, and a moved or renamed one starts empty. Nothing is written into the project. A page filled from a pack (`web/CLAUDE.md`, "A packed project") holds every project at one path, so there the hash is of the manifest's name, and games of one origin keep their values apart.
- **When.** A file is read at the first use of its side. `CoreManager` writes a change at the end of its frame or idle cycle without a disk sync (`Flushed`) and syncs once at quit. A failed write is not tried again before the next change. `Clear()` deletes the file at once. The editor and the player that share a file each read it once and write it whole: with both open on one project the last writer drops the other's values and can bring back what `play.clearSaves` removed.
- **Unreadable is not empty.** A file that answers `ReadFailed` (another program holds it, it is over the size limit) is nothing the store may write over. The first read waits for it for a moment; after that the side lives in memory, and every write reads the file first and writes nothing while it still fails. Once read, the values are merged: what the run set or removed wins. `Get` never reads again, so a run that changes nothing keeps seeing nothing.
- **A refused file** (`Corrupt`, `WrongGame`, a version) is one warning and an empty store. It stays until the first write, which renames it to `<slot>.save.refused` (replacing an older one) and writes nothing when it cannot; `Clear()` leaves that file. An entry over a limit is dropped. The file is the envelope with the game `BagiScriptStore`.

## How an app uses it

```cpp
// The state: a reflected class. Only BE_REFLECT_FIELD members are saved.
struct MyState {
    BE_CLASS(MyState)
    BE_REFLECT_FIELD int32_t score = 0;
    BE_REFLECT_FIELD String board;
};

constexpr SaveSchema kSchema{"MyGame", 2, 1};  // writes version 2, reads 1 and 2

SaveGameService service(CoreManager::GetFileSystem());  // a CoreManager getter comes with a later slice
service.Initialize(saveFolder);

if (auto saved = service.Save("slot1", kSchema, state); !saved) {
    LOG_ERROR(saved.error().detail);
}

MyState loaded;  // a temporary: the live state is replaced only after a success
if (auto info = service.Load("slot1", kSchema, loaded)) {
    if (info->version < 2) { /* fix up the older data */ }
    state = std::move(loaded);
} else if (info.error().kind == SaveErrorKind::NotFound) {
    // no save yet
} else {
    LOG_ERROR(info.error().detail);
}
```

The engine keeps one slot of its own in an app's folder: `audio`, the player's sound levels (`Audio/CLAUDE.md`, "The player's levels"); an app does not name a slot of its own so.

A state that is not a reflected class passes lambdas instead: `service.Save(slot, schema, [&](ISerializer& s) { ... })` and `service.Load(slot, schema, [&](IDeserializer& d) { ... })`; the lambdas see the object `state` as the current scope. A reflected vector of structs by value saves, loads and is edited by the property visitor (the inspector) through the container overloads of `PropertyVisitorDispatch.h`; a type the inspector must not edit keeps a non-template `PropVisit::Visit` overload that does nothing, as `BECore/UI/UIVariant.h` does for `Vector<UIVariant>`.
