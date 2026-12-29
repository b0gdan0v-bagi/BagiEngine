# FileSystem Module Guidelines

## Overview

`FileSystem` (`CoreManager::GetFileSystem()`, calls documented in `FileSystem.h`) maps virtual paths to real ones through named mount points; engine code and XML configs only use virtual paths.

## Content roots and layers

A **content root** is a directory with `config/` and/or `assets/` inside; roots are ordered from lowest to highest priority. A desktop app executable has two, the engine checkout and the app on top. The web build adds the engine's `web/` overlay (`web/config/`, for the browser) and, over it, the app's `web/config/` when the page holds that folder (`web/CLAUDE.md`, "An app's overlay"). A mount point has one **layer** per root that has the folder, and a lookup goes through the layers from the top: a file replaces the file of the same relative path below it as a whole.

`main.cpp` adds the roots (`AddContentRoot`) before `Application::Initialize()`. The desktop paths of the checkouts come from one generated source per target (`be_link_content_roots`; a `-D` define would put the checkout path into every object's cache key). On the web they are virtual paths inside the preloaded package (`be_web_configure_target`, `cmake/BagiWeb.cmake`). The gtest environment adds the engine root only.

- **On a phone** (`BundledContent.h`, Android) the content is a bundle in the APK that the app may open but not list, so `main.cpp` unpacks it into `<storage>/bagi-unpacked` first, once per build, and takes its roots, the `mobile/config` overlay on top (`mobile/CLAUDE.md`). A folder `bagi` must never exist in the storage: SDL opens a relative path there before the assets, so the copy would be read as the source and no update would be seen.
- **Packaged executable** (`PackagedContent.h`, written by `tools/export/`): a desktop executable whose folder holds `bagi-package.txt` takes `content/engine` and `content/app` (and `content/platform`, when there, on top) beside itself and none of the checkout paths. The marker decides, not a `content/` folder, which may sit beside a developer's build and would silently replace the checkouts. In an app made from a project `content/app` holds its `project.xml`, from which `BagiPlayer` takes its name and start scene (`FindManifestRoot`); it is **not** opened as a project folder, which takes writes (the package is sealed) and keys the script store by its path, so a moved app would lose its values. The marker's third line `no-editor-switch`, which only the editor's export writes (its app runs the editor's program), turns Ctrl+Shift+E and Ctrl+Shift+P off.
- **A package that takes no writes** (the marker's second line: `editor`, the editor's, or `app`: an app's macOS app and every release package of an app, which `package_desktop.py` marks; a debug package has no second line and keeps writing into its own folder) has its writes moved out by `main.cpp`, after the project is opened and after the cook, which must not read an extra layer. A working folder of `/` (Finder, `open`) or the executable's own (a double click on Windows) moves to a per-user folder (`PackageUserDirectory`, one per app so apps share no files), so relative writes such as `engine.log` work. An app's package names it by `PackageApplicationName`: the program without `.exe`, so Windows and macOS agree. An editor's package by `EditorApplicationName`: the plain editor shares `Player` with the player, any other editor has `<program> Editor`, so two editor apps, and an app's editor and its game, do not shadow each other's content edits. With no project and no `--content-overlay` the overlay lies below it, one per engine version, so an update is not shadowed by older edits.

**An app's version and changelog** (`AppRelease.h`; `tools/changelog/CLAUDE.md`, "An app's changelog"): `FindAppRelease(FileSystem::GetContentRoots())` gives them for an app's own "what is new" view, from a checkout or a desktop package. Web pages and APKs carry neither file, so there it gives none.

## Project folder

`--project=<dir>` (`ProjectFolder.h`; `main.cpp`, before the cook and the application) opens a folder with `project.xml` at its root (`tools/player/CLAUDE.md`). `SetProjectFolder` adds it as the **last** content root: it wins over the engine, the app and a package, and the cook reads it. `WriteTarget` maps a file outside it into it, so the lower roots are not written; a folder that is or holds one of them is refused, before anything in it is migrated.

**Agent files** of a new project (MCP settings, `AGENTS.md`, `CLAUDE.md`; `ProjectAgentConfig.h`) hold no token. They come from code because a template cannot carry dot-named files (writers and packaging skip them) and a `CLAUDE.md` under `tools/player/templates/` would be a nested one of this repository; a file the template has stays.

**Versions.** Before the folder is mounted, the `contentVersion` of the manifest and of every content file below `<project>/config` is read; anything above `kContentVersion` refuses the open. The files decide what is old, not the manifest. An older project is migrated first by the program's own steps (`ProjectMigration.h`, `Migrate/CLAUDE.md`; no Python, so a package and the web migrate too), originals kept under `<project>/.bagi-backup/`; it is refused instead with `--content-overlay`, when the dry pass fails, or when a file is still old afterwards. A newer `engineVersion` only warns: branches share engine numbers with gaps, so it does not say what a tree reads. Every writer of content calls `NoteProjectFileWritten` after its write; the call also counts the write for the restore points, so a writer that skips it gets no point.

**The sent build of a folder** (`SentProject.h`). A folder that came from the builds or was sent to them records which build in `.bagi-backup/builds.json`: there because a send leaves that folder out, so the record never travels, and it is moved and deleted with the project. Whether the person edited the folder since is told by a fingerprint of the files a send takes. A migration on open renews the record of a folder that had no edits, so it is not one. The names left out are those of `bagi-ci`'s pack and change together with it. A file that cannot be read, or a link that leads nowhere or loops, leaves the answer unknown.

**`sources/`** at a project's root is where what assets are made from lies (generator scripts, `.blend` files): no export copies it, since they take the mounts only, while a send and the restore points take it as any folder.

**Restore points** (`ProjectHistory.h`). The editor's own store, not git: the downloaded editor cannot count on git, and a repository of the person's own is not written into. It lies in `.bagi-backup/history/`, where a send does not look, and holds the files a send takes (`ProjectFileList.h` lists them for both), less those it cannot read. A record names every file by path and SHA-256, and each content is copied once, before the record that names it. Nothing there is synced to the disk, so a power loss may damage what was written last. A damaged record is refused when read, and the history goes on after it. What the records name is kept in memory (`ProjectHistoryIndex.h`), never in a file, which would have to be trusted against damage: a record is parsed once, and again when its size or write time moved, since another editor writes into the same store and contents are removed on the index's word. While a kept record does not read, no content is removed. A copy is trusted by its size only to skip reading an unmoved file; it is checked by content, and written again, whenever its file is read (a restore reads every file), and `FindCopy` checks it before it answers. When the editor makes points and restores one: `Widgets/Feedback/CLAUDE.md`, "Project history".

**Left out.** What cannot be read (a file another program holds, a link that leads nowhere, a folder that cannot be listed) is left out of the point, which names it, where a send refuses. A restore never removes, empties or writes over what its point left out or what cannot be read now: it has no way back. Such a record is of version 2, so that an editor that does not know of this refuses it instead of removing those files.

A **restore** reads every file first (a size and time may hide a change) and makes that state a point, checks each path and copy, and only then removes and writes; it never goes through a symbolic link, and a file too large to copy is left as it is and named, not destroyed. Each record names who made a content, and a move or a restore keeps the maker: `LastAuthorOf` answers whether a file may be replaced without asking.

## Content overlay

`--content-overlay=<dir>` (read by `Application::Initialize` before `FileSystem::Initialize`; a missing value or a folder that cannot be made stops the start-up) sends editor writes into a copy, in either run mode, so a QA run touches no tracked content file. `<dir>/config` and `<dir>/assets` are mounted **last**, so a file there, one a previous run left too, wins as a whole. `WriteTarget` maps a resolved file into `<dir>`; with no overlay the project folder stands for `<dir>`. The writers (`ConfigManager::SaveConfig`, `UINodeFileSession::Save`) call it, and `GetMountedPath` answers with the overlay's folder. **Not covered:** what is written under `GetRootPath()` (the Generate panel's presets and sets, the `config/imgui.ini` of a build without the editor) and anything that does not ask the file system for its path.

**A browser editor page** passes the flag itself when it has `Module.bagiEdits`: the overlay is a folder the page keeps in IndexedDB, so a reload shows the edits. Its other calls are in `EditLayer.h`, the page's side in `web/CLAUDE.md`, "`edits.js`". A removal cannot be made on a page.

**A phone's editor** passes it too (`src/main.cpp`, Android with the editor): the overlay is `<storage>/bagi-edits`, beside the unpacked content, which an update replaces, so the saves outlive it. `SetFolderEditLayer` makes `EditLayer.h` answer for that folder: its `base.txt` records the content stamp and content version the edits were made on, so after an update the editor warns, and a file of the layer still wins over the new content. Discard removes the layer's `config` and `assets` and restarts nothing.

## Lookup and the rule for virtual paths

`ResolvePath` tries: an absolute path as given, then the mount point of the first segment layer by layer from the top, then relative to each root, top first, then relative to the current directory. A missing file gives an empty path, not an error.

**Absolute paths** are for the real paths of the editor and the command line. `ResolveContentPath` is for a loader fed from content data: it gives an absolute path only from inside the content roots, the project, the overlay or a mount layer. Every loader of a path from content takes it. `AllowPickedFile` lets through one file the person picked, never one that content named. On Windows `ResolvePath` itself refuses a network or device path (`PathIsNetwork`) from outside them, before the disk is asked: asking makes Windows connect to the named host and sign in there, and a scene of somebody else's project names such paths. A project on a share keeps working. A mapped network drive letter is not detected.

**The rule** (`IsConfinedVirtualPath`), because content and save paths come from data: relative, with no `..` or empty name and no NUL; on Windows also no `:` and no name of dots and spaces (`PathIsConfined` of `File/Path.h`; the mount name ends at a `\` on every platform). `ResolvePath` (unless the path is absolute), `PathInTopLayer` and `FileWatcher` refuse the rest and normalise nothing for the caller. The rule is lexical: a link inside a layer is followed.

`FindInTopLayer(mount, name)` is the lookup for content only: the highest layer that has a regular file, never a root or the working directory.

With no content root added, `Initialize()` takes the first directory with a `config/` folder, walking up from the working directory, so a target not built through `be_add_app_executable` must be started inside the repository tree.

## Threads

The mount table has a lock of its own, so `Mount`, `Unmount`, `AllowPickedFile` and the lookups (`ResolvePath`, `ResolveContentPath` and `Exists`, the layer queries, `EnumerateFiles`, `WriteTarget`) may run on any thread at once. The content roots, the overlay and the project folder have none: they are set before `Initialize()`, so before any worker. Two calls are not one step: a lookup between an `Unmount` and the `Mount` that follows finds the name unmounted, and `EnumerateFiles` walks the layers as they were when it began.

## Files a page does not carry

A web page does not preload the `streamed/` folders (`tools/web/CLAUDE.md`, "Streamed folders"). `RemoteContent` (`CoreManager::GetRemoteContent()`, main thread only) brings such a file into the page's file system while somebody holds it, so what reads it then reads any file. For the rest `ResolvePath` and `Exists` answer that there is none.

- **A holder** (`MakeHold()`) takes virtual paths and node file refs. A path brings the file itself, its `<path>.ktx2` and, for a config XML, its `.bin`; a ref brings the files of its index entry. What the index does not list is there already.
- **One download per file** however many holders. The last release aborts it, or takes the file out at the first `Update()` in which no load is on its way: a cancelled background load may still read it, and would log an error for a file nobody wants.
- **A failed file** stays failed while it is held; the next holder after all let go asks again.
- **Without an index** (every other platform, a page with nothing streamed) everything is there at once.
- **The index is read before `FileSystem::Initialize`** and the folders of its files are made: a layer whose `config/` or `assets/` holds streamed files only would else not be mounted.
- The downloads are behind `IRemoteBackend`; the page's calls `Module.bagiStreamed` (`web/streamed.js`). A test brings an index and a backend of its own (`EngineEnvironment::UseRemoteContent`).

## Rules

- Never build asset or config paths by concatenating strings or file calls; pass the virtual path to `FileSystem`, `ResourceManager` or `ConfigManager`.
- Mount-point names are `PoolString`s; the engine's own are `MountPoints::assets` / `config` (`MountPoints.h`).
- Writes go through the resolved real path, not relative to the working directory. An edited engine default is written back into the engine checkout (where it was found), not copied into the app, unless a project or overlay is set.
- A resolved real path is read and written through `BECore/File/` (`File/CLAUDE.md`), not a stream. A test reaches a host path through `tests/Common/TestFiles.h`.
- Saves go into the mounted `saves` folder through `SaveGameService` (`Save/CLAUDE.md`), not by hand.

## FileWatcher

`FileWatcher` (`FileWatcher.h`, one per `CoreManager`) reports a change of a file (`WatchFile`) or a folder, recursive (`WatchFolder`). The watch ends with its move-only `FileWatchHandle`, which must not outlive the watcher. The callback gets the **virtual** path and one kind of change, "changed": one that must tell a removal from a write asks `FileSystem::Exists`. A consumer that could not use the change sets `ok = false` and `error`; only `Apply` reports it back.

- **Main thread only**, for the calls and every callback. A backend may post from its own thread into a queue that `Update()` takes once per frame and once per idle cycle of the manual clock, so it cannot grow while no frame runs; a quiet frame takes no lock and allocates nothing. A handle destroyed inside a callback is safe; `Stop()` is not for a callback.
- **Subscribing.** An app or a component that needs "this file changed" calls `WatchFile` or `WatchFolder` of `CoreManager::GetFileWatcher()` and keeps the handle as a member; where nothing watches, the handle is inactive and nothing is called. The callbacks of one path run in the order their watches were made, and the engine's are made at start (`CoreManager::StartFileWatching`), so a changed image is already in its texture and a changed screen already rebuilt. Instances of a changed node file are replaced later in the frame (`NodeFileSync`): follow them by `ScenesRestoredEvent`, not by a watch.
- **The setting.** `fileWatch` of `ApplicationConfig.xml` is `Auto` (default), `On` or `Off`. `Auto` watches in the Editor run mode or in a build with asserts on (nobody edits files next to a Release app); the web never watches. `ShouldWatchFiles` is the pure rule.
- **Inactive handle** (`IsActive()` false): the watcher is not running, the path is under no mount point or fails the rule for virtual paths, or its folder exists in no layer. A folder that appears later is not picked up.
- **Layers.** A path is watched in every layer that has the folder; a file changed in two is one notification.
- **Trap: a file watch watches the parent directory** and filters by name: an editor saves through a temp file and a rename, which makes no event on the replaced file.
- **Coalescing.** One pending entry per (watch, virtual path), delivered once quiet for `kFileWatchSettleSeconds`, counted from the `Update` that took the post. `Update(nowSeconds)` takes the clock so a test needs no sleep.
- **A main loop that waits** (`Time/CLAUDE.md`): every post wakes it; hot reload by polling is a timer (`GetTickInterval`).

### Backends

Backends (`IFileWatchBackend`) watch directories and post real paths; `MakePlatformFileWatchBackend()` picks one. One typed suite holds the contract (`FileWatchBackendTest`); a native backend is added to its list.

| Platform | Backend | Thread |
|----------|---------|--------|
| macOS | `FSEventsFileWatchBackend` | a serial dispatch queue |
| Linux | `InotifyFileWatchBackend` | `Thread("FileWatch")` |
| Windows | `WindowsFileWatchBackend` | `Thread("FileWatch")` |
| web | none | |
| other | `PollingFileWatchBackend` | none, looks from `Tick` |

A backend that lost events (overflow, a dropped-event flag) posts every file below the root (`PostTree`), not the folder, since the facade routes files.

- **Polling** is the fallback and the reference for the contract; a poll with no change only stats and allocates nothing. **Trap: a folder's stamp is coarse**, so a file made right after a listing can leave it unchanged; a freshly stamped folder is listed again until the stamp is old. It cannot see a rewrite that keeps write time and size, nor a file made and removed between two looks.
- **FSEvents:** `Shutdown` waits on the queue before the callback's state goes, so no post comes after it. **Trap: fseventsd drops events silently** under many file events (no flag reaches the stream): nothing polls for them, `Rescan` finds them, and a test that waits for a post here skips when none came. **Trap: FSEvents reports real paths** (`/private/var/...` for `/var/...`), so each directory keeps its canonical form for matching and reports in the form the facade added.
- **inotify** is not recursive: a recursive directory gets a watch per subfolder (a link to a folder is not followed), and a folder made later is watched on `CREATE` and its contents posted.
- **Windows:** `RemoveDirectory` cancels the read and waits for its completion before the buffer, whose address is the completion key, goes.

### Rescan and apply

The owner's two-step answer to a lost or missed event. The watcher keeps a **baseline** (write time and size of every watched file), taken when a watch is made and moved at every delivery, so a delivered change is not listed. `Rescan()` returns the pending changes (added, changed, removed) with the `consumer` names of the watches (an argument of `Watch*`, default the watched path) and delivers nothing. `Apply()` / `Apply(paths)` look again and deliver at once, without the settle window, dropping a native notice of the same state, and report per path whether the consumers were `ok`. Both cost a `stat` per watched file: for a request (the `File changes` panel, `files_rescan` / `files_apply`, `FileWatchControl.h`), never per frame or on a timer. Main thread, not from a callback.
