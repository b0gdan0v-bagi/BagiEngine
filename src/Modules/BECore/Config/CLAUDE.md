# Config Module Guidelines

## Overview

Every file under `config/` (the engine's and the app's layers) is loaded at start-up, a new one also while watched ("Hot reload"), and read through `ConfigManager`. pugixml sits behind thin wrappers; reflected objects are filled by the serialization layer (`.claude/rules/reflection-module.md`).

## Components

- `XmlDocument` keeps what a person wrote (comments, declaration, text outside the root). `GetRoot()` is the root **element**, not the first child. `SaveToFile` lays the text out like the file on disk (`XmlLayoutMerge`; canonical text when the old layout cannot be carried, the DOM always wins), writes nothing when nothing changed, is atomic and follows a symbolic link.
- **Refused whole** (`GetRefusal()`): a text nested deeper than `ReaderLimits::kMaxXmlNesting` elements, and a file over `kMaxXmlDocumentBytes`. Whole, not cut: pugixml removes a subtree recursively and the indented writer takes time square in the depth, so a deep tree is refused right after the parse, before anything edits it, and a save over such a file on disk keeps none of its layout. Code that may remove a deep subtree of a DOM uses `XmlDepth.h`.
- `XmlTextPatch` edits start tags and removes or inserts elements in the text and leaves every other byte: a pugixml re-save loses quote style, `<a />` forms and wrapping, and a person's files (`config/nodes/*.xml`) are read in a diff.
- `StringXmlWriter`: every XML save to a `String` goes through it, no local writer.
- `CreateDeserializer(name)` is the one way to read a named config through the reflection; the result must not outlive a `ReloadConfig` of it. `OpenDeserializer(virtualPath)` does the same for a file, `.xml` or `.bin` by extension.
- A loader of a config that holds one type and refuses it as a whole goes through `TypedConfig.h`: a cooked document has no element name, so its stamp is what keeps another type from passing for an empty one.
- `MakeFromConfig<T>(name)` (`ConfigFactory.h`) returns defaults for a missing config, keeps what could be read and logs each error and finding, under a `ValueLinkScope` of the config's name (`Values/CLAUDE.md`). Include it from `.cpp` files only (pulls in `CoreManager.h`).

## Content file limits

A content file is untrusted input. A scene or node file past a limit of `XmlDocument` ("Components") is refused whole by the scene loader too, what files and patches compose deeper than the depth limit is cut, and a reference past a limit of the nesting (`kMaxNodeNestingDepth`, `kMaxNestedNodeReferences`) is dropped. Each sets `cutByLimit` (`Scene/SceneNodeFiles.h`).

**What a limit cut is not saved over.** A scene save, in both `SceneSaveMode`s, is refused when a load of the file's `<scene>` is `cutByLimit`, and for as long as the live scene is `Scene::IsCutByLimit()` (built without the content), since the files may be fixed after the load: only loading it again clears that (a `SceneStateSnapshot` carries the mark, and a changed node file that would compose past a limit is not taken into its instances). A node file document's save is refused when what it nests is cut. No scene save, document save or node file made from a node writes a file deeper than the limit, and no save through `XmlDocument` or `ConfigManager` one over `kMaxXmlDocumentBytes`.

**What did not load is kept.** A `<node ref>` of a `<scene>` that did not load, whatever the reason, stays in the file as written, with its overrides and comments, when the scene is saved, also after its file was repaired: the live scene has nothing for it, so only loading the scene again brings it back. `Scene::GetUnloadedReferences()` holds these.

Where the written scene would lose one, the save is refused in both `SceneSaveMode`s, writes nothing and names the node file: what holds its line was moved, removed (on purpose too, which the writer cannot tell) or is written anew, or the `<scene>` would be rewritten whole; an instance would be written inline while its node file nests one that does not load; or one that a node file writes, and the scene was built without, loads by now, so it takes loading the scene again.

## ConfigManager

Read configs through `CoreManager::GetConfigManager()`; do not load engine configs with `LoadFromVirtualPath()`.

- `Initialize()` loads every `.xml` and `.bin` of every layer of the `config` mount point, recursively and in parallel, and blocks.
- The key is the **file stem**. The upper layer wins and replaces the **whole** file, never merged: an app's `SceneConfig.xml` replaces the engine's. Two files of one extension and stem in one layer: which wins depends on the OS listing.
- A node file (under `nodes/` of its layer, `Scene/CLAUDE.md`, "Node files") loads as a config too but **yields its stem** to any file outside `nodes/`, since a looked-up name means a config. One that yields is not in `GetAllConfigNames()`, so prefix node files with the app name.
- `SaveConfig` writes to the file the config was read from, the layer that won; with a content overlay into `FileSystem::WriteTarget` of it (`FileSystem/CLAUDE.md`), the original copied there first to keep the layout.
- `SaveConfig` first compares the file with what the document reflects (`GetConfigDiskState`, by the hash of "Hot reload") and writes nothing over a change no reload has read: none ran (no watcher, not settled yet) or it failed (a file that does not parse, such as one with conflict markers). `SaveConfigOverDisk` is for a person who chose to drop that change. A deleted or moved file is refused once and written anew by the next save, since nothing is there to lose. `CheckSave` is the same check for a caller that has to know before it changes the document. `SaveConfigText` compares nothing: its caller patched the text it has just read, or compares the bytes itself. Under a content overlay a copy that appeared there after the load is compared too, and `ReloadConfig` reads it.
- `GetConfig` returns an invalid `XmlNode` for an unknown name: check it.
- Editor calls: `SaveConfig`, `SaveConfigOverDisk`, `SaveConfigText` (writes the caller's bytes, for text already patched), `ReloadConfig` and `CreateConfig`. The last one is for the first save of a file a product does not ship, into the top layer; a file that is there but did not load is never written over. `CreateContentDocument` is the same for a document of a content root. After any reload, a file changed on disk included, an `XmlNode` held from before is fetched again.

## Binary configs

`config/Name.bin` is a cooked binary document with a content stamp (`.claude/rules/reflection-module.md`, "Binary Format"), keyed and layered like XML. A `.xml` and a `.bin` of one stem **in one layer** are one `LOG_ERROR` and the stem gets no file of that kind from any layer: a lower layer's file under an error would be a stale config read unseen.

- A `.bin` that fails validation or the stamp check is one `LOG_ERROR` and the config is absent (cook again).
- A binary read reports no findings, so `--strict-config` does not reach a `.bin`: typos are found in the XML, and the cook (`Cook/CLAUDE.md`) fails on every finding.
- **XML-only, by design:** `GetConfig` and so every reader that parses by hand (such a config stays XML until reflected), the save and reload calls (`false`), the hot reload (a new `.bin` is loaded, a changed one is ignored) and the editors. A cooked file is read-only.
- A `SceneConfig.bin` and node `.bin` files are read by the scene loader with no `kContentVersion` check: the stamp stands for it, the cook checked the XML. Node files are read by the hashed `LoadFromFile`, because an adopted block is never freed and a node file is read at every instantiation.

## Content root documents

`LoadContentRoots(registry)` adds the documents of the content roots (`Cook/CLAUDE.md`, "The read of a content document") as configs named `<root>/<type folder>/<id>`; a stem has no `/`, so no name meets a real config. The config editor's model calls it, `Initialize()` does not, so an app pays nothing. A source document is an XML config like any other (`SaveConfig` writes the content overlay), a cooked one a read-only binary config. While "Hot reload" is on, each root's mount is watched and a loaded document whose file changed is reloaded, with the same events; nothing else there is read, so a new document file waits for the next start and a removed one stays loaded. `CreateContentDocument` writes a new one into the top layer of its root's mount and adds it, refusing a name that either form holds in any layer and a folder spelled in another case than the disk's, which the next start would list under another name. `GetContentDocumentPath` is its virtual path, since the file lies outside the `config` mount.

## Hot reload and `ConfigChangedEvent`

`StartWatching(FileWatcher&)` (only when `fileWatch` says so, `FileSystem/CLAUDE.md`, "FileWatcher") watches the `config` mount point. The manager keeps a **hash of the file text each document reflects** and reloads only when the text differs, which stops the echo of its own `SaveConfig` and the duplicate posts of one save.

- **Failure is an event, not a change:** a file that does not parse, or is gone, leaves the old document and emits `ConfigReloadFailedEvent{name, reason}` with no `ConfigChangedEvent`. The hash stays, so restoring the old text reads nothing anew, and a `ConfigChangedEvent` (`Reloaded`) follows it: a listener that was told of the failure hears that the file is the document again. `ReloadConfig` called by hand returns `false` and emits nothing. The same holds for a new file that cannot be used: the name stays absent and the next change tries again.
- **A new file** (a `.xml` or `.bin` that no loaded config owns, of a stem that is not loaded; a config that failed at start and was fixed is one) is loaded on the main thread, chosen by the rules of `Initialize()`, so it need not be the file that changed. A new file of a loaded stem is not read: the layers are read again at the next start. A removed file leaves its config loaded.
- `ConfigChangedEvent` also follows `SaveConfig`, `SaveConfigText`, `CreateConfig`, `CreateContentDocument`, `ReloadConfig` and `NotifyConfigChanged(name)` (for an in-place change of the cached document). Its `cause` (`Saved`, `Reloaded`, `Edited`, `Added` for a new file) lets a listener answer a save and not every edit. It comes on the main thread after `_writeMutex` is released, so a subscriber may call the manager, and reads its nodes and deserializers again.

## Reading values

**A config DOM holds comments**, so a reader walks elements only: `XmlNode::Children()` does, a loop over a pugi node tests `node_element`.

- Prefer a reflected struct plus `MakeFromConfig<T>` (`ApplicationConfig`, `AppsConfig` are the shape) over hand-written attribute loops, which are for small fixed shapes not yet reflected. Do not construct an `XmlDeserializer` for a named config.
- A caller of `CreateDeserializer` or `OpenDeserializer` whose document holds `Value` fields opens its own `ValueLinkScope(name)`.
- A setting a project must not choose is read through `OpenProgramConfig` (`ProgramConfig.h`): the program's own file, never one of the open project.
- `SetStrictValues(true)` is opt-in for a config whose bad boolean or number must be an error and not a zero (`ApplicationConfig`).

**Findings of a config load:** a read through `CreateDeserializer` reports an unknown key, a missing `required` field and a value outside `range` as `LOG_WARNING` `Config 'X': path: message`, so a typo never silently does nothing. `--strict-config` makes them errors, and also what a read would pass over, such as a repeated element (`reflection-module.md`, "Serialization"). A reader that drives the deserializer itself calls `FinishLoad()` before it logs; one that takes keys of the same file beside the reflected struct calls `NoteKnownKey`. Never switch the mode off to silence a config. An app checks its own files with `ExpectConfigFilesClean` (`tests/Common/ConfigFilesCheck.h`).

A list of factory objects (widgets, log sinks, assert handlers) is a reflected holder with one `Vector<IntrusivePtr<Base>>` field read by `MakeFromConfig<Holder>`, not a `type` loop with your own `AbstractFactory` call. The loader skips `enabled="false"` and an element without `type`, reports an unknown `type`, and drops an element whose `Initialize` returns `false`, where the base declares one.

## Adding a config

1. Drop `config/<Name>.xml`; it is found by name at the next start, and a running watcher loads it at once.
2. Read it with `MakeFromConfig<T>` or `GetConfig`; a name the engine reads in more than one place goes into `ConfigNames.h`.
3. For typed editing in the editor, register its type with `CookableConfig<T>` (`Cook/CLAUDE.md`, "Registering a config"); without it the editor shows the file as text.

## Field help

`config/FieldHelpConfig.xml` holds the engine's descriptions of component fields, `config/AppFieldHelpConfig.xml` an app's (another stem, because a file of the same name would replace the engine's whole). They merge entry by entry: the component's own class over a parent, for one class the app over the engine, the field's `tooltip` attribute last. Editor data, read through the file system (`FieldHelp.h`); the cook copies it.

Such a pair of files that the program reads and saves itself (this one and the particle presets) goes through `LayeredConfigFile.h`: the topmost layer's file is read and saved, a file in no layer is made in the top one for an app's and the bottom one for the engine's, a file that was not read is never saved over, and a write goes through `FileSystem::WriteTarget` and is noted to the open project. What a save merges, and what it does about a deleted file, is each owner's rule.

## Content version

A **content file** is a `config/` file whose root is `SceneManager` or `node` (`IsContentRoot`, `ContentVersion.h`). Its root carries `contentVersion="N"`; no attribute is version 1. The engine reads exactly one number, `kContentVersion`: a format change old files cannot satisfy adds a step to `Migrate/Steps/` and bumps it (`Migrate/CLAUDE.md`). Other files carry no version; a step that rewrites some takes them as documents (`Migrate/CLAUDE.md`, "Steps").

- Files are never upgraded in memory: a loader compares and refuses, and the tool stamps them, an app's together with the engine's. The refusal names the file, both versions and what to do: `python3 engine/tools/migrate/migrate.py <your app folder>` for an older file, "update the engine" for a newer one.
- `LoadSceneManagerFromConfig()` gives an older, newer or malformed `SceneConfig` one `LOG_ERROR` and an empty `SceneManager`; `MakeFileSystemNodeLoader` drops such a node file. `LoadSceneManager(XmlNode, ...)` and `MakeDirectoryNodeLoader` do not check, so inline XML of tests needs no stamp; `CheckContentVersion` is the pure check.
- The stamp is not part of the scene: node expansion removes it from the inserted copy, and the editor's save keeps the `SceneConfig` root as it is.
- An app's own steps use `contentVersion.<track>`, which no engine loader reads; its test runs the tool with `--check`, and `ExpectContentFilesAtCurrentVersion` (`tests/Common/ContentFilesCheck.h`) checks a folder.
