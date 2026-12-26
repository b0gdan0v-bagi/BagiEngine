# Asset Browser (the panel Files)

The editor's view of the content files. Editor only: the folder is in the `BE_WITH_EDITOR` regex of `src/CMakeLists.txt` (`.claude/rules/widgets-module.md`).

The window is an asset, `config/panels/AssetBrowserPanel.xml` (`Files###AssetBrowser`, hidden at start, opened by the UI and Animation workspaces, `view.assetBrowser`; the format: `src/Widgets/PanelAssets/CLAUDE.md`), over `AssetBrowserPanelModel` and the slots of `AssetBrowserSlots`: the chips (`assetKinds`) and the list with its path line (`assetTree`) are C++, the rest is the asset's. The tree's rules and commands: `Tree/CLAUDE.md`.

## Catalog

`AssetCatalog` (no ImGui, no `CoreManager`, works over any `FileSystem`; `AssetCatalogTest`) holds what the last `Rebuild` found.

- **What is listed.** The files of the mounts `assets` and `config`, every layer, a file of several layers once, whose extension is in the table `kAssetExtensions` (`AssetCatalog.cpp`; the listing and `AssetKindOfName`, which the file watch asks, both read it, so they agree). Anything else (`.ini`, a `.bin` that is no config, licence texts, temp files) does not exist for the browser, and neither does a sidecar (`IsAssetSidecar`): a `*.artgen.json` record of a generation or a `*.blendsource.json` record of where a model's `.blend` is. After them comes the file of every loaded config (`AssetConfigFiles.h`, registered by the config editor's model), so that a cooked one and a document of a content root on another mount are listed too, as `Config`; such a mount is a top row, open at first, and the panel watches it (the inspector windows do not). A new asset extension of the engine is a row of the table; one only an app knows is added by `AddAssetExtension` (a registered suffix of an asset inspector does that), listed as `Other` from the next `Rebuild` on.
- **Kinds** (`AssetKind`, `BECore/Resource/AssetKind.h`). The name decides, `.ui.xml` and `.material.xml` before `.xml`; a `.r16` is a `HeightMap` (`BECore/Terrain/CLAUDE.md`). A `.xml` under `config` is told by the file in its top layer: `SceneConfig.xml` is `Scene`, a document element `<node>` is `Node`, anything else, an unreadable file included, is `Config`. A source document of a registered content root (`Cook/ContentRoot.h`) is `Config` on any mount, told by its path alone, and so is a loaded config's file that would be `Other`; any other `.xml` under `assets` is `Other`.
- **Folders** are those that hold a listed file at some depth, so an empty folder is not shown; a parent comes before its children (`PathCompare` order).
- **Shown files** (`CollectShown`, the asset picker's list, not the panel's): with no search and the filter `All`, those directly in the folder (empty: the root above the mounts); otherwise every match below it, the search a substring of the file name only, ASCII case ignored.

## The texture list

`TextureAssetList` (`TextureAssetList.{h,cpp}`, no ImGui; `TextureAssetListTest`) is the list behind the sprite editor view's `textures` rows; the pickers of the editor list through a catalog of their own (`src/Widgets/FieldDrawers/CLAUDE.md`, "Pickers"). It is apart from the catalog and the file watch: a mount is listed at its first read and then only on a rescan, which every reader sees through the list's version.

## Model and refresh

`AssetBrowserPanelModel` (no ImGui; `AssetBrowserPanelModelTest`) holds the `AssetBrowserView` the panel binds to, the catalog, the `AssetTree` and the selection. Its seams (`SetFileSystem`, `SetWatcher`, `SetEviction`) are set before `Initialize`.

- **Rebuilt only on a cause.** The catalog at the first `Update`, after a watch notice or `assetBrowser.rescan`; the tree's rows when the catalog, the search, the filter, an open folder, the recent files or the files an agent changed moved. A steady `Update` allocates nothing.
- **A notice only marks.** The watches (consumer `AssetBrowser`, both mounts) never rebuild: the next `Update` does, once for however many files changed, and a closed panel, which is not updated, rebuilds nothing. The one thing done in the callback is the eviction of a changed or removed texture from the resource cache, because the cache has other users than an open browser; a texture that `TextureHotReload` reloads in place is not evicted (`BECore/Resource/CLAUDE.md`, "Reload of a changed image"). A path that is neither listed nor a folder (`imgui.ini`, a `.tmp`) is ignored; a folder reported as itself (a rename or a move) marks the catalog and evicts the textures that were under it.
- **After a rebuild** a selected file that is gone is deselected.
- **`Reveal(path)`** brings a new or renamed file into sight: search and filter cleared, folders opened, file selected and scrolled to.
- **Shown from outside.** Another module emits `AssetRevealRequestEvent` (`AssetEvents.h`: a virtual path, or a chip with no path) and the model answers it with its own subscription, closed panel included: it opens the panel (never toggles it), brings it to the front, makes it the page of a paged layout, then reveals the path or sets the chip with the search cleared. An unlisted path is a line in the panel. The command `view.configEditor` is that request for the chip `Configs`, and `view.spriteLibrary` for the sprite library's file, or for the chip `Sprites` where the content has none.
- **No watcher** (`FileSystem/CLAUDE.md`, "FileWatcher": the web, `fileWatch="Off"`, or `Auto` in a Release build that started in Play mode and was switched to the editor): the watches are inactive and **Rescan** is the way to see a change. It lists the files again and evicts nothing, so a texture rewritten meanwhile stays the cached picture, unless an asset inspector window is open on it (those read their own files again).

## Window and slots

`AssetBrowserSlots` (ImGui, a member of the model).

- **A slot notes, the model applies.** A click on a row or a tile goes to `NoteFolderClick` / `NoteAssetClick` and is applied in `EndUpdate`, so the rows never change while they are walked. A file is chosen by a released press, a folder's click (`IsTreeRowChosen`) opens or closes it, and the chosen file's detail stands under the list (`Tree/CLAUDE.md`, "The chosen file").
- **A double click on a file** selects it and asks for its window: `NoteAssetOpen`, sent in `EndUpdate` as `AssetOpenRequestEvent` (`AssetEvents.h`), which the asset inspectors answer (`src/Widgets/AssetInspector/CLAUDE.md`).
- **The selection is told:** `EndUpdate` sends `AssetSelectedEvent` (`AssetEvents.h`, the asset's virtual path, empty for none) when the selected path differs from the one last told, so a click, a rename that moves the selection and a delete that clears it are one event each and a steady frame sends none. The Todo tab reads it (`src/Widgets/Todo/CLAUDE.md`, "The context"), and the config editor's model selects the config of a chosen `Config`.

## Drag and drop

`AssetDrag.{h,cpp}` is the whole contract: a panel draws a source with `DrawAssetDragSource` and takes a drop with `AcceptAssetDrop`, and none handles the ImGui payload (`BE_ASSET`) itself (`AssetDropInspectorTest`).

- **Sources.** A file row or a tile, of a draggable kind (`IsDraggableAsset`): `Texture`, `Font`, `Sound`, `UiDocument`, `Node`, `Model`, `Material`, `HeightMap`. A path that does not fit the payload starts no drag, because a cut path would name another file.
- **Targets** name the kinds they take and no disabled item is one, so a read-only field and a locked node take nothing and show no highlight. A delivered payload is handed out as a copy: ImGui frees its bytes when the target ends.
- **An inspector field** takes a file when it is a string marked `BE_FIELD_ATTRS(asset(<Kind>))` (an app's field the same way; `reflection-module.md`): `ImGuiPropertyVisitor` writes the virtual path, and draws a picker of that kind's files beside it (`src/Widgets/FieldDrawers/CLAUDE.md`, "Pickers"). An unmarked string takes nothing, since a dropped path would silently spoil a free text. A custom inspector asks for the drop itself, as the sprite renderer's texture field does (not while a sprite id locks it).
- **The viewport** takes the kinds a scene makes a node of (`MakesSceneNode`: `Texture`, `Font`, `Sound`, `Node`; `widgets-module.md`, "Scene Editor Conventions"). The others have no one obvious component; a `Material` is what a renderer draws with and no node, and a `Model` (`.glb`) goes onto an `asset(Model)` field only, because the drop point is a place of the 2D scene and says nothing in 3D.

## Who uses a file

`FindAssetReferences` (`AssetReferences.{h,cpp}`, no ImGui; `AssetReferencesTest`) answers with (file, line) pairs, from the saved files only. A missed use breaks content silently, so every doubt counts as a use.

- **Sources.** The `.xml`, `.html`, `.rml`, `.css`, `.rcss` and `.json` files of the mounts `assets` and `config`, each as its top layer has it, and the `.json` files below `<GetRootPath()>/artgen/` (presets and sets, which name pictures from the content root). The asset itself and sidecars are no users.
- **A use** is the whole virtual path standing on its own (never a piece of a longer path), ASCII case ignored and `\` read as `/`, because macOS and Windows open either; XML references and JSON escapes are decoded; a comment of markup or of a style sheet is not read. A path with `./` or `..` steps counts, and in HTML, RML and style files also a link relative to the file's folder.
- **A node file** is also used by its reference: `ref="nodes/X"`, and, when the reference has a folder, the text `nodes/X` anywhere (an app's component may hold one).
- **Could not be checked** (`unchecked`, never "unused"): a file that cannot be read or holds a zero byte (UTF-16), a folder that cannot be listed, and a linked folder, which no listing of content enters.
- **Scripts** are not among the sources: `FindScriptReferences` reads the `.luau` files of `assets` for the callers that must not miss one (`asset_delete`).
- **Never seen:** names written or built in C++, cooked `.bin` content, files outside these roots, and a sprite id or a font family, which use the library's or `TextConfig`'s entry (that entry is the use of the file).

## The content check

`CheckContentAssets` (`AssetReferences.{h,cpp}`; `AssetReferencesTest`) reads each source once and answers `missing`, `unused` and `unchecked` (as above; a `SceneConfig.xml` that does not parse is one too). Here the doubt goes the other way: a name the check cannot be sure of is not reported as missing.

- **Missing, a path.** In the mount sources (not `artgen/`: its paths start at the content root and are not shipped), a path that starts with `assets/` or `config/`, ends in a listed extension and that no layer has, ASCII case ignored; `config/X.xml` is there when `X.bin` is. A name with a space is read only when it is a whole quoted, bracketed or element text. Not judged: comments (those of an embedded `<style>` too), a piece of a longer path or of a URL, folders, unlisted extensions, patterns (`*`, `%`, `$`, `<name>`), relative links and links that start with `/`. A text that shows an example path therefore writes it as a pattern.
- **Missing, a node.** A `ref` of a `<node>` element of a scene or node file that is no valid reference or has no `config/<ref>.xml` or `.bin`; the line is the element's.
- **Unused.** A listed file of a kind that may be deleted ("Delete and rename"), a file of the content root itself by the same rule (`ResolveContentRootFile`), that no source uses by "Who uses a file". So the engine's files are never an app's unused ones, and a file only code names is listed.

## Import and listing

`AssetImport.{h,cpp}` (no ImGui, no `CoreManager`: every service a parameter; `AssetImportTest`) copies a file from anywhere on this machine into the app's `assets/`. `CheckAssetImport` decides and reads the source, `ImportAsset` writes. A refusal is an `AssetImportCode` and one sentence; the disk, the library and the resource cache stay as they were (a folder the call made stays).

- **Which files.** An absolute path of an existing regular file, read through links, at most `kMaxImportBytes`; `Texture`, `Font`, `Sound`, `Model` or `HeightMap` by its extension, and what the extension says as far as it is cheap to tell: a picture and a sound decode, a font begins with its magic bytes, a `.glb` is read by `ImportGlb()` through `InspectModel()` (what `--check-model` runs), so a model the engine would not load is `unsupported_asset` with the importer's own sentence (a height map the same, with that of `FindR16Side`), and a read one carries its counts and warnings (`model` of the plan and of `AssetImported`). Anything else is `unsupported_asset` with the right door: a script is `script_write`, a scene, node file, screen, material or config the `doc_*` and `scene_*` tools.
- **Where.** The folder is `assets` or `assets/<part>/...` (parts `A-Z a-z 0-9 _ -`, at most `kMaxImportFolderDepth`), by default one per kind (`DefaultImportFolder`); the name is the rename rule of `AssetFileOps` (`IsAssetStem`), by default the source's stem, and the extension the source's in lower case. The file goes into the top layer of the mount (`PathInTopLayer`), so `--content-overlay` and `--project` are honoured, and never through a symbolic link below the mount folder.
- **No replace.** A name any layer has, ASCII case ignored (`CheckAssetNameFree`, the check of a rename), is `asset_exists`: replacing a file needs the reload of everything that uses it, which only the Generate panel's accept does.
- **A height map from a picture** (`heightMap` of the request): a square 16-bit grayscale PNG of a height field's side is written as the `.r16`, values unscaled, the top row the -Z edge. Only on request, since a `.png` is otherwise a texture. A person's request is the texture window's **Make height map**, shown when `IsHeightMapPicture`.
- **A sprite entry** (a picture only) is `AcceptedSpriteEntry` stored with `StoreSpriteEntry` and the library's save; a taken sprite name is `sprite_exists` before anything is written, and a failed save removes the copied file.
- **Not here.** The person's Import button and a native file dialog. The agent's door is the control method `asset_import`, which takes the path, not an `editor_commands` row.
- **Listing.** `ListAssets` (`AssetListing.{h,cpp}`; `AssetListingTest`) answers the content files by `AssetKind` name (ASCII case ignored), folder below, name substring and limit, sorted by path with `total` and `truncated`; a picture also names the library entries that use it. Each call lists the disk afresh, so a large project stalls a frame and the answer is ahead of a panel that has not rescanned.

## Making a file

`AssetMake.{h,cpp}` (no ImGui, no `CoreManager`; `AssetMakeTest`) draws a simple shape into a PNG, synthesizes a simple sound into a 16-bit mono WAV or writes a flat `.r16` height map, for a placeholder where there is no file to bring in. It places and writes through the import's own steps (`CheckAssetNames`, `PlaceAsset`, `WriteAsset`), so names, refusals and the sprite entry are those above. A member that belongs to the other sort (`pitch` of a picture) is refused, not ignored. The same request gives the same bytes: noise is drawn from a fixed seed. A picture's edge is smoothed over one pixel and its colour channels are the same outside the shape, so filtering leaves no dark fringe.

The person's side is the toolbar's **New** (`assetBrowser.make`): a popup over `AssetMakeView`, with Create and Cancel as `assetBrowser.confirm` and `cancel`. A refusal stays in the popup; a new file is revealed, so that nothing hides it (`AssetBrowserPanelModelTest`).

- **The kinds** are the shapes, sounds and the height map (its side picked from a list of the sides a height field has), then the rows of `ContentDocuments::AppendNewKinds`, so a new content kind needs no change here. Left out: a file that is there, and the reason rows of kinds that are no document. A document nothing makes is disabled, its reason the tooltip.
- **A content kind** takes a path (fixed for a kind of one file) and, when it has choices, one of them, and is made by `ContentDocuments::Create` as an agent's `doc_open` is. A screen, material or node file is closed again, since nobody edits it yet; a config, bindings or strings document stays open, its source having no `Close`. Then the file's window is asked for.

## Delete and rename

`AssetFileOps.{h,cpp}` (no ImGui; `AssetFileOpsTest`) is the one place that decides and does it. It destroys and moves the owner's files, so a case it cannot be sure of is refused with a sentence, the disk unchanged. It has no undo but the project's history.

- **Which file** (`ResolveContentRootFile`). An asset of a mount point whose top file lies in that mount folder of `GetRootPath()` itself: an app never changes the engine's file, although the engine's checkout lies below the app's root. No symbolic link between the root and the file. Never with a content overlay, which cannot express a removal.
- **Which kinds.** `Texture`, `Font`, `Sound`, `UiDocument`, `Node`, `Model`, `Material`, `HeightMap` and `Other`. A config of the mount `config` and a scene file stay: code reads them by name, which no reference check sees. A document of a content root on `assets` is changed as an `Other` file (`AssetChangeKind`); a cooked file and a file of another mount are refused. A `.luau` of `assets/`, which the browser does not list, may go too (`asset_delete`).
- **A new name** replaces the stem; the folder and the extension (`.ui.xml`, `.ui.html` and `.material.xml` whole, `AssetRenameStem`) stay. `A-Z a-z 0-9 _ -`, single inner dots too except for a node file, whose reference must stay valid. Refused: a name any layer has (ASCII case ignored, so content stays portable), one that differs from the old only by case, one that makes another kind of file, and a node name some layer holds cooked.
- **The lower layer.** The answer says when the old path still leads somewhere (`lowerLayerShows`): the engine's file, or a node's cooked form. A cooked form in the root's own layer (`cookedFormStays`) is told apart for the panel's sentences: that layer is read first, so it answers even over an engine's file. Neither a delete nor a rename takes it.
- A sidecar stays where it is, and nothing rewrites the content that names the old path.

## Delete and rename in the panel

The toolbar's **Rename** and **Delete** act on the selected file through a modal of the asset (`assetBrowser.rename|delete|confirm|cancel`; `AssetBrowserPanelModelTest`).

- **Off with the reason as the tooltip** while the file rules refuse it or any editor document is unsaved (`GetEditorDocuments`): the reference check reads saved files, and a later Save would write the old path back.
- **When that is decided.** It reads the disk and `Collect()` allocates, so never per frame: on a new selection or catalog, after any editor command and when the pointer comes back over the panel (the slot says where it is). A button can therefore be stale for a while; the command and the confirm check again.
- **The dialog** reads the users when it opens and lists them; with users, or files that could not be checked, the button says "anyway". Nothing is rewritten.
- **Confirm** acts only on what the dialog showed: an unsaved document, a refusal, a changed file or a changed list of users is said in the dialog, which then shows the new state and waits for another confirm. Closing the panel drops the question.
- **After it** the old path is evicted from the resource cache (a cached texture that a lower layer still shows is read again in place, `TextureHotReload::Reload`), the files are listed again and the renamed file is revealed; a failure, or an old path that still leads to a file, is a line in the panel. A done change is told as `AssetMovedEvent` (`AssetEvents.h`), which the asset inspectors follow.
