# Asset inspectors

The window of one asset, opened by a double click in the Asset Browser. Editor only: the folder is in `BE_EDITOR_WIDGET_FOLDERS` (`cmake/BagiEngine.cmake`). The host and the registry use no ImGui and are tested without it (`AssetInspectorHostTest`, `AssetInspectorRegistryTest`); `AssetInspectorWidget` draws them (`AssetInspectorWidgetTest`, an ImGui context with no backend). `tests/BECore/AssetInspectorProbe.h` fakes an inspector.

## The inspector

`AssetInspector.h` is the contract: `IAssetInspector` is what one window shows below its common part, made per window from an `AssetInspectorContext` (the virtual path, the kind, the file system and the `ContentDocuments` of the `doc_*` methods, which `AssetInspectorHost::SetDocuments` replaces in a test). Whatever it takes, its destructor gives back. Its path never changes: a renamed file gets a new window and a new inspector. An inspector that edits hears where the focus is (`OnFocusGained`, `OnHidden`), is offered editor commands (`RunCommand`) and says when it wrote its own file (`TakeFileWritten`).

## The registry

`AssetInspectorRegistry` says which type a file gets. A type is an id, an `AssetKind` or a file name suffix (`.deck.json`), and a factory.

- **Lookup:** the longest suffix the file name ends in (ASCII case ignored) wins over the kind. Of two registrations for the same suffix or the same kind the later wins, and a registered one wins over a built-in, so an app replaces the engine's. A file no type takes has a window with the common part alone.
- **Built-in types** are added by one function in `AssetInspectorRegistry.cpp` that the first lookup calls (a static initializer in a file nothing refers to is dropped by the linker). One is a built-in of a suffix (`.skeleton.xml`, `AddBuiltInSuffix`) and adds no extension to the Asset Browser, which `RegisterSuffix` would.
- **An app's kind of file** is registered from a static initializer or at start-up, under `#if BE_WITH_EDITOR`, in a module that links `RuntimeModule`; the translation unit must be linked in, as for a field drawer (`src/Widgets/FieldDrawers/CLAUDE.md`, "An app's drawer"):

```cpp
const bool _registeredDeck = [] {
    AssetInspectorRegistry::GetInstance().RegisterSuffix("deck"_intern, ".deck.json",
        [](const AssetInspectorContext& context) -> UniquePtr<IAssetInspector> { return MakeUnique<DeckInspector>(context); });
    return true;
}();
```

A suffix whose extension the Asset Browser does not list (`.deck`) adds it to the listing as `Other`, so the new file can be opened (`AssetBrowser/CLAUDE.md`, "Catalog").

## The host

`AssetInspectorHost` owns the windows, at most one per asset.

- **`Open`** takes exactly a path the asset catalog lists, which is made again on the call, or the path of an open window whose file is gone, so that one is still raised: a text from a client is compared with those and never interned before it matched a listed file. It answers opened, raised, a scene file (no window: the one scene file holds every scene, so the caller shows the Scene Editor) or a refusal with a sentence.
- **The common part** (the real file and the users of `FindAssetReferences`) is read on open, after a change of the file ("Following the disk") and by `CheckReferences`, never per frame, because it reads every content source.
- **`Close` only marks.** `ApplyPending`, between two frames, destroys: the draw data of the frame in which a window closed still names the textures of its inspector. An `Open` before that brings the window back with its inspector.

## Following the disk

The host watches both asset mounts (consumer `AssetInspector`). A notice only marks the windows it concerns: those of the path, those below a folder reported as itself, and for a style sheet every `.ui.html` window, since any of them may link it. The next `ApplyPending` looks at each, and at a window whose inspector wrote its file, which needs no watch:

| The file | The window |
|----------|------------|
| is in a layer | the path is evicted from the resource cache (see below), `OnFileChanged`, the common part is read again |
| is gone | closes; with `HasUnsavedEdits` it stays, with a warning line that goes when the file is back |

- **A cached texture** is not evicted: `TextureHotReload` reads it again into the same object, at the call (`BECore/Resource/CLAUDE.md`, "Reload of a changed image").
- **A material file** is not evicted: `MaterialDocumentSource` updates its resource in place (`Renderer/Material/CLAUDE.md`, "The resource").
- **A model file** is not evicted either: `ModelHotReload` replaces the cached one, only by a file that imports (`BECore/Model/CLAUDE.md`, "Reload of a changed file").
- **A delete or rename of the Asset Browser** (`AssetMovedEvent`) is followed at once. A renamed asset gets a new window that takes the old one's dock node, or position and size; a deleted one is looked at as above, so one a lower layer still shows keeps its window. A window with unsaved edits does not move, because its inspector holds them for the old path.
- **Elsewhere** a rename looks like a delete: a watcher cannot tell them apart.
- **`assetBrowser.rescan`** makes every window look, also with the browser's panel closed: the only way where nothing watches (the web, a Release build switched from Play) and the way to find a change the watch lost.

## Windows

`AssetInspectorWidget` (`<widget type="AssetInspectorWidget"/>` of `WidgetsConfig.xml`; an app with its own file adds the line, or a double click does nothing) draws them.

- **Order in `WidgetsConfig.xml`:** after `ImGuiWidget`, the Config Editor and the Asset Browser. Widgets die last created first, so the inspectors die while the ImGui context and the Config Editor's model they use are alive.
- **A window** docks like any other; a new one floats, cascaded. Its ImGui id is the asset's path (`###AssetInspector/<virtual path>`), so ImGui keeps its place per asset; open windows are not opened again after a restart or a mode switch. A second open brings it to the front, selecting its tab in a dock. In a paged layout (Phone, Chat) a window fills the area under the bar, never docks and keeps its title bar and close button (`BeginPhonePage`, role `Floating`).
- **Content:** the common part (path, kind, real file, the users, in a list that scrolls when long, with "Check again"), then the inspector's `Draw`, only while the window shows: a collapsed window or a tab behind another draws nothing of it. Its inspector hears `OnHidden`, and the focus arrives anew when it shows. A window with unsaved edits carries ImGui's unsaved mark.
- **Commands:** `assetBrowser.rescan` is the widget's; any other goes to the inspectors until one takes it.
- **A scene file** shows and focuses the Scene Editor (`EditorPanelRegistry`, the window `Scene Editor`). No scene is switched and nothing is saved or discarded.

## The config window

`ConfigAssetInspector`, the built-in type of the kind `Config`, is another editor of the Config Editor's sessions (`ConfigEditor/CLAUDE.md`, "Sessions"): the objects or the XML tree through its own `ConfigSessionView`, Save, Reload (asks first when there are unsaved edits), the "changed on disk" line and the note of text mode.

- **It owns no edit.** It marks the session shown and finds the store in each call. So the window, the panel and `doc_*` see one document with one history, closing the window asks nothing and drops nothing, and `editor_state` lists what it left unsaved.
- **Undo and save.** While it has the focus and shows it is the undo target and claims `config.save` (`ConfigDocumentStore::ClaimSave`), with or without the Config Editor panel open; hidden or closed, it gives both back. `edit.undo`, `edit.redo` and `config.save` reach it only while it is the target.
- **The disk** is followed by the config manager's hot reload, as in the panel, never by the window's own notice: a reload on it would drop edits. A deleted file keeps the loaded config, so Save writes it again, and a Reload that discards the edits lets the window close.
- **Refused, with a line saying why:** the sprite library's file (the Sprite Library edits it); a file that is not the loaded config of its name, since a config is known by its stem and another layer or folder may win it, or the file was made after the start; an editor with no Config Editor panel, which keeps the store.

## The node file window

`XmlDocumentAssetInspector` is what this window and the material window share: the document of the `ContentDocuments`, the undo target, `config.save`, the Save toolbar and the lines under it.

`NodeAssetInspector`, the built-in type of the kind `Node`, is a window over the one `NodeFileDocument` that `ContentDocuments` keeps: a toolbar (Save, the unsaved mark, the notes of a save), the tree of the file's nodes (the hierarchy panel over `NodeFileHierarchySource`) and, for the selected node, its name, the node file it comes from when it is an instance, its layer and its components, drawn by the Scene Editor's `RenderComponentInspector` over nodes that no scene holds (every registered component draws so).

- **It owns no edit**, as the config window: so `doc_set`, the control API's `undo`, the window and `editor_state` see one document with one history, and closing the window drops nothing. The document is opened once; a file the documents refuse (it does not parse, a cooked `.bin` is above it, its node is a `<node ref>`) shows the reason and takes no edit, and the next change of the file tries again.
- **Two trees, one write per gesture.** `NodeFileView` makes an edited and a reference tree from `MakeView()` when the document's revision moved, and reads no file otherwise. The widgets change the edited one; when no item is held, `NodeFileEdits` turns the difference into leaf writes and `SetMany` writes them as one step, and the next frame makes the trees again, the selection kept by its path. One write per gesture, because a step of `XmlFileDocument` holds whole forms and never merges (a drag would fill the history), and a rotation is several leaves. A click in the tree waits until the edit being left is written. A write by another writer during a gesture takes the view from under it and the gesture's edit is lost.
- **Refused, with a line and nothing written:** adding, removing or renaming a node, adding or removing a component, an element inserted into or removed from a list, an `Optional` engaged, any change that is no leaf of the document, and a write below an instance that no override can say (its node file is to be edited). The view then returns to the document's state.
- **Undo and save** are the config window's rules, but `config.save` is claimed only where a Config Editor store exists. **The disk:** the host's notice calls `OnFileChanged`, which is the document's `Refresh` (it moves unsaved edits onto the new file and drops the steps); a file that no longer loads leaves the last state under the reason. A deleted file whose window stays for unsaved edits cannot be saved until it is back, since the document patches the file that is there.

## The material window

`MaterialAssetInspector`, the built-in type of the suffix `.material.xml`, is a window over the file's `MaterialDocument`, with the node file window's rules for ownership, a refused file, undo, save and the disk.

- **The view.** `MaterialInspectorView` (no ImGui) is made again only when the document's revision or the shaders' moves (a shader was replaced), so a steady frame neither compiles a shader nor builds a string. The shader combo leaves out the other members of a surface shader's family: a material names the family.
- **A gesture** is held in the window: each change of a dragged value goes to the loaded resource by `MaterialDocument::Preview`, and one step is written when no item is held. A window that hides or closes mid-gesture previews the document again. A write by another writer or a replaced shader during a gesture wins: the view is made from it and the held item is let go.
- **Picks** (a combo, a box, a picker, a reset) are one step each. The click that picks can be the one that left a typed field, so a pick writes or takes along the value still held. A sprite wins over a path, so picking one source of a texture clears the other.
- A texture set from a path has a combo for each axis of its wrap; a row with a `spriteId` and a sprite material have none, since nothing reads the wraps there.
- A name the file has and the shader lacks is listed apart and can only be removed.
- **The preview** (`MaterialPreview`, no ImGui, over `ModelPreview`) stands above the values, which scroll in a child of their own, so it stays in view while they are tuned; in a short window it gives height up to them. It shows the loaded resource on a sphere, a cube, a flat square facing the viewer or a picked model in its rest pose, so what a drag holds shows at once. A file that stops reading keeps its picture; one that never read has none.
  - Lit by the directional and ambient light of the active scene, else the defaults of `Scene3D`; the light stays in the world while the view turns. No shadow pass, so the `Shadowed` members of a shader family are not seen here.
  - The shape and the picked model are view state: no step of the document, and not kept for another window.
  - The pickers are drawn before the picture: a swap of the model must come ahead of the frame's draw of it ("Model" below). The picture and its drag are `DrawPreviewPicture`, the model window's too.
- **A sprite material** (`MaterialResource::FitsSprite()`, asked every frame, so a pick of another shader switches the preview) has a sprite shader, which the 3D path refuses, so it is drawn by the 2D path on a flat picture: a picked texture, or a generated disc whose transparent margin leaves room for what a shader draws outside the opaque part. The picture and the four per-sprite values are view state, as the shape is. The row of the texture the engine binds to what is drawn is left out, and a renderer without materials shows the plain picture with a line that says so. Its target follows the rules of "UI document" below.

## The views

They edit nothing (the model window's levels aside), and what they cannot load is a warning line (`AssetInspectorText.h`) that the next change of the file takes back; a screen read with errors shows what could be read under the line. Their tests drive the widget through `tests/BECore/AssetViewTestSupport.h`.

- **Texture** (`TextureAssetInspector`): the picture on a checker, its size, and the sprites that use it (`ForEachSpriteOfTexture`: drawn from it, or packed into an atlas with it as the source). They are read from the live library in every frame, with no copy, so unsaved edits of the Sprite Library show. The handle is a `SpriteTextureCache`, which waits for the renderer before it lets go of an evicted picture.
- **Sound** (`SoundAssetInspector`): length, rate and channels, Play and Stop on `AudioBus::Ui` of the core's `AudioManager`, and a line while that bus or the master is muted. It stops its sound on a change of the file and in its destructor.
- **Font** (`FontAssetInspector`): the family and a sample the person can change, at a few sizes, laid out and rasterized in output pixels as an app's text is, one `ImDrawList::AddImage` per glyph. Its `FontAtlas`es are its own, because `FontAtlasLibrary` keeps an atlas as long as the renderer: a closed window and a changed file free their pages, after `IRenderer::WaitIdle`. A lost device (`RenderEvents::DeviceResetEvent`) and another renderer free them too, since nothing else makes a page again; another pixel density only adds atlases. With no renderer there is no sample.
- **UI document** (`UIDocumentAssetInspector` over the pure `UIDocumentPreview`): the screen of a `.ui.xml` or `.ui.html`, landscape or portrait, fitted and never above 100%. The preview is a `UICanvasLayout` with the default canvas settings (a document names no canvas) and the engine's `UIEnvironment` with no window: no scene, component or input, so what the screen reads (`UIVars`, `UIStrings`, the theme, the user scale) is the editor's, and a region no one publishes leaves its element to the parent. It shows the screen settled, so a paused or unmoved game clock cannot freeze a transition half way.
  - It draws into an `IRenderTarget` of its own, in every frame in which the window shows, from the widget's `Update`: there nothing has drawn into the back buffer yet, which Vulkan requires of an offscreen pass. The view transform and the opacity are put back.
  - A target is released only before the frame names it (a change of shape or renderer in `Render`) or between frames (the inspector's destructor), so no draw data keeps a dead one. A renderer that makes none is asked once per shape.
- **Model** (`ModelAssetInspector` over the pure `ModelPreview`, `.glb`): the counts, the import warnings, the clips to play and scrub, and the model in the pose, turned by a drag. No scene or component: the preview has its own `ModelAnimator`, `Renderer3D` and GPU form of the model, and draws into its target as the UI document does, by the same rules for the target.
  - **Levels of detail:** the window lists each level's triangles; its buttons make (the default numbers; others are `model_make_lods`') and remove them with `MakeAssetModelLods`, and `TakeFileWritten` leaves the reload to the host. A file that is not the app's own has them disabled with the reason.
  - A `ModelPreview` also takes a model made in memory, a material over its surfaces, lights and a view from its caller (the material window).
  - The model's GPU form and the `Renderer3D` go after `IRenderer::WaitIdle` (a change of the file, a swap of the model, another renderer, the end of the window). A renderer that refuses the model or a target is not asked again in every frame; without 3D the reason stands in place of the picture and the rest works.
  - It plays by the editor's frame time, only in frames that draw the window: game time stands still while the editor edits.
- **Skeleton** (`SkeletonAssetInspector` over the pure `SkeletonPreview`, `.skeleton.xml` by suffix, so under `assets/` and `config/` alike): the counts, the sprites the Sprite Library has no picture for as warning lines, the clips to play and scrub, the skins as checkboxes (skin 0 is always on), the events the last steps passed, and the skeleton in the pose. No scene or component: the preview has its own animator, pose, `SkeletonSpriteSet` bound through the `TextureLibrary` and target, drawn as the UI document is, by the same rules for the target.
  - The picture is fitted once to the bounds of the setup pose (per read, skin set and bind), never per frame, so a clip that leaves them is cut and a walk does not breathe. The sprites are rebound when the library's revision moves, and let go after `IRenderer::WaitIdle` (a change of the file, another renderer, the end of the window). A skeleton whose setup pose draws nothing says why in place of the picture.
  - `.skeleton.bin` is not registered: the suffix's last extension, `.bin`, would put every binary file into the Asset Browser; a binary skeleton is cooked from the xml. It plays by the editor's frame time, only in frames that draw the window.

## Control API

`asset_open` and `asset_inspectors` (`AssetInspectorControl`, `AssetInspectorControlTest`; the protocol: `.claude/rules/control-editor-api.md`) live as long as the widget, which registers them, and so do `asset_list`, `asset_import`, `asset_make`, `asset_delete`, `model_check` and `model_make_lods` (`AssetFilesControl`, `AssetFilesControlTest`; the widget holds their seams: the library and its save, the host's file system, eviction and model reload). `asset_open` goes through `AssetInspectorWidget::Open`, as a double click does, so the two cannot differ.
