# Resource Module Guidelines

## Overview

Loading, caching and lifetime of app assets: blocking, task (`Task<T>`) and background (`Request`) loading, a reference-counted cache and pluggable loaders. The headers carry one or two sentences of contract per call; the usage example is under "ResourceManager API" and `XmlResource` with `XmlResourceLoader` is the reference pair; this file records the rules and the non-obvious parts.

## Architecture

```
ResourceManager (CoreManager::GetResourceManager())
    ├── ResourceCache        thread-safe (SharedMutex); Evict drops one path, a budget the least recently used
    └── IResourceLoader[]    picked by file extension via CanLoad()
         ├── XmlResourceLoader   (.xml  → XmlResource)
         ├── SDLTextureLoader / VulkanTextureLoader / SdlGpuTextureLoader / WebGlTextureLoader   (images → ITexture of the active renderer, read by `ReadImageFile` of `CoreSDL/ImageFile.h`, never `IMG_Load`: straight alpha on every platform)
         ├── FontLoader          (.ttf/.otf → Font, CPU only; `Text/CLAUDE.md`)
         ├── AudioClipLoader     (.wav/.ogg → AudioClip, decoded whole on the CPU; `Audio/CLAUDE.md`)
         ├── ModelLoader         (.glb → ModelResource, CPU only; `Model/CLAUDE.md`)
         ├── SkeletonLoader      (.skeleton.xml/.skeleton.bin → SkeletonResource, CPU only, validated; `Skeleton2D/CLAUDE.md`)
         ├── UIDocumentLoader    (.ui.xml → UIDocument; `UI/CLAUDE.md`)
         ├── UIWebDocumentLoader (.ui.html → UIDocument, the web-style front-end; `UI/CLAUDE.md`)
         └── MaterialLoader    (.material.xml → MaterialResource, parse only; `Renderer/Material/CLAUDE.md`)

IResource (RefCountedAtomic, BE_CLASS(IResource, FACTORY_BASE))
    ├── XmlResource
    └── Font
```

- `ResourceState` (`CORE_ENUM`): `Unloaded` → `Loading` → `Loaded` or `Failed`.
- `ResourceHandle<T>` wraps `IntrusivePtr<T>`: explicit `bool` for validity, `->` / `*`.
- `TextureLibrary` (`CoreManager::GetTextureLibrary()`) maps sprite names to texture path + source rect. It is loaded from `TextureLibrary.xml` (the active app's `config/`, the engine ships none) after `ConfigManager`; a missing file leaves the library empty until the first save makes it, and `SpriteRendererComponent` and the texture editor use it. See "TextureLibrary" below.

## TextureLibrary

`SpriteEntry` (`name`, `texturePath`, `srcRect`, and the optional `atlas`, `mipmaps` and `compress`) is a reflected struct, so its fields are exactly the attributes of the file: `<root><sprites><sprite name texturePath><srcRect x y w h/></sprite>...</sprites></root>` (`PoolString` attributes, `Rect` the child object `srcRect`). The field names stay without an underscore because `UISprite`, `SpriteRendererComponent` and the texture editor use them. `BE_CLASS` gives the struct a vptr, so `SpriteEntry` is no longer an aggregate: make one by default construction and assign the fields.

- **Atlas link:** `atlas` (`SpriteAtlasLink`: the group `name`, and an optional `source`: `SpriteSource` with `texturePath` and `rect`) is engaged only for a sprite that belongs to an atlas group, and `source` only while the sprite is **packed**: its own `texturePath` and `srcRect` then point into the atlas file and `source` is where Unpack puts them back. A third, `pack` (`AtlasPackRecord`: `padding`, `sizeMode` as the name of the editor's enum, `maxSide`), holds the settings the group was last packed with, so a repack from elsewhere (the Generate panel's Accept) reproduces the owner's atlas; it is plain data here and the editor converts it. All are written only when engaged (`<atlas name="ui"><source texturePath><rect x y w h/></source><pack padding sizeMode maxSide/></atlas>`), so a file without atlases reads and writes as before; a missing `atlas` is no group, and an older engine ignores the element (`--strict-config` warns about it). `TextureLibrary.xml` is no content file (`tools/migrate/CLAUDE.md`), so there is no migration step. The library only carries the link; the packing rules are `Widgets/TextureEditor/SpriteAtlas`.

- **Mipmaps:** `<sprite name="Pixels" texturePath="assets/pixels.png" mipmaps="false">` opts **the whole file** out of mip chains; the attribute is written only when given. `MipsFor(texturePath)` is the pure rule both file loaders ask (SDL again after a device reset): no chain when any sprite of that path says `false`; a path with packed sprites (`atlas.source`) is limited to `1 + floor(log2(padding))` levels of `atlas.pack.padding` (no record: one level), the smallest limit winning; else the full chain (`.claude/rules/rendering-module.md`, "Mipmaps"). Paths are compared as written. A cached texture keeps its levels until evicted. A picture used only by path is opted out by adding an entry that names it. ArtGen's Accept keeps the attribute of the sprite it replaces.

- **Compress:** `compress="false"` on a sprite keeps **the whole file** out of the texture cook (`CompressFor`; `src/Modules/TextureCook/CLAUDE.md`), for a picture whose pixels must not change. Written only when given; ArtGen's Accept keeps it. A texture load reads the cooked `<picture>.ktx2` while the picture lies beside it unchanged and no sprite says `false`, and the picture otherwise (a stale or broken cooked file is a warning).

- **Pure halves:** `Load(IDeserializer&)` and `Write(ISerializer&) const` need no engine services and no file (tests: `tests/BECore/TextureLibraryTest.cpp`, on `XmlDeserializer::LoadFromString` and `XmlSerializer`). `Load` clears the library, skips an entry without a `name` (silently), lets a repeated name overwrite in place and reads numbers leniently (the default `IDeserializer`, a malformed number is 0; not strict values). `Write` always writes `sprites`, also when empty, in insertion order.
- **Revision:** `GetRevision()` is a counter that every change moves (`Load`, `AddOrUpdate`, `Insert`, `Remove` of an entry, a `Rename` that renamed); a read and a call that changed nothing leave it. A holder of resolved sprites (`SkeletonSpriteSet`) compares it with what it saw at its bind and binds again when it moved: a plain integer compare per frame, no event, no allocation.
- **Editing:** `Insert(entry, at)` puts an entry at a position (a client's insert); `Rename(from, to)` keeps the entry's position and data and refuses (false, nothing changed) a missing `from`, an empty `to` or a `to` that names another entry (`AddOrUpdate` would overwrite it); `MakeUniqueName(base)` is `base`, else `base_2`, `base_3`, ... for an Add.
- **Glue:** `Initialize()` = `ConfigManager::CreateDeserializer("TextureLibrary")` (null: the library stays empty, no message) + `Load` + `LogDeserializeErrors`. `Save()` = `WriteInto(root)` over the cached document root, then `SaveConfig`; with no library config it writes a fresh document through `CreateConfig`, which refuses a file that did not load, so that one is never overwritten. `WriteInto(pugi::xml_node)` is the pure half: it writes into an `XmlSerializer` and replaces the `sprites` child **where it stands** (`insert_copy_before` + `remove_child`; `append_copy` when the file has none), so the other children and the comments of the file keep their place, and `XmlDocument::SaveToFile` keeps the layout of the lines it did not touch: an Accept changes only the sprite lines. That replace is the only `pugi` left; a `ConfigManager` helper for "replace a section of a config" is for the editors' slice.
- **Hand-written array:** `Write` and `Load` call `BeginArray("sprites", "sprite", count)` themselves, because a reflected `Vector<SpriteEntry>` is written with `<item>` elements and the file has `<sprite>`. `Load` reserves the entries and the index for `count` (an upper bound: a nameless entry is skipped and a repeat overwrites); the index is a flat open-addressing table over the entries (one block), so a load allocates a few blocks whatever the number of sprites.
- **Cooked form:** the library has no reflected root of its own, so a cooked `TextureLibrary.bin` is stamped as `TextureLibraryFile` (one `Vector<SpriteEntry> sprites`, never filled by the engine, it only names the layout) and holds what `Write` writes: the binary form ignores element names, so `Write` and `TextureLibraryFile::Serialize` give the same bytes. A change to `SpriteEntry` or its links moves the layout hash of the holder and so makes an old `.bin` stale (cook again). `Initialize()` reads the `.bin` through `CreateDeserializer` unchanged; the cooked file is the normalised library (nameless entries gone, a repeated name once).
- **Other children of `<sprites>`:** only `<sprite>` elements are entries. An element of another name is skipped and reported as unknown by the load diagnostics; neither it nor a comment counts, so the index in the path of a bad sprite is its position among the `<sprite>` elements.

## Asset parts

One asset file holds the data of several consumers, so a headless run does not load what only a window needs. A reflected class has a purpose (`BE_CLASS(Name, PURPOSE=sim|visual|editor)`, default `Common`, declared per class and not inherited; `.claude/rules/reflection-module.md`), and `AssetParts.h` loads a file one part at a time.

- **Layout:** `<name>.asset.xml` is `<asset><sim><T .../></sim><visual>...</visual><editor>...</editor></asset>`: one object per part under the part's name, the object named by its type like in a `LoadSerialized` file. A part may be absent. A `.bin` whole file is read the same way (`BeginObject` by part name); the engine splits only XML, `.bin` splitting is left to `asset-pak`.
- **`LoadSerializedPart<T>(path, part)`** (the logic of both calls is `OpenAssetPart`) enters `<part>` and then `<T>` and never visits another part, so no object of another part is created or filled and a headless build need not link the visual classes. It sets the deserializer's **purpose filter** (`IDeserializer::SetPurposeFilter`) to the part: any reflected object whose purpose is neither `Common` nor the part (a field, an array element, a factory element) is an error at its path and is not filled, and a factory element is refused before `Create`. If `T` itself is refused, the result is a default object plus the error line. Errors are logged like `LoadSerialized` does. A reader without a filter (every other load) accepts everything.
- **Error paths** start at the document root of the whole file (`sim.PartSimHolder.field`) but at the part's first child in a split file (`PartSimHolder.field`): the split file's root is the part element itself.
- **Split files:** `SplitAssetFile` (the packer step) writes `gem.sim.xml`, `gem.visual.xml` and `gem.editor.xml` for the parts present (`SplitPartPath`; only `.asset.xml` names split) and removes the file of a part that is gone, so the files mirror the source (what cannot be removed makes it fail, like a failed write); `SplitAssetXml` is the pure text half. `asset-pak` packs the split files and needs no knowledge of the format.
- **Which split serves:** beside a whole file only the one in the **real folder of the whole file that wins the layers**, and only with a **strictly later** write time; otherwise the part of the whole file. So a layer overrides an asset with its whole file (a lower layer's split never beats it), and a split alone in a higher layer overrides nothing. Splits written into another output folder serve only where no layer has the whole file; there the split path is resolved through the layers (a build that ships splits only).
- **Why times:** an equal time (coarse stamps, a copy or a package that gives every file one time) counts as stale, because the whole file is always the right content. The split holds no hash of its source: that would change the format and make every part load read the whole file. The hole that stays: a whole file put back with an **older** write time keeps its old split until it is split again.
- **Build-time check:** the generator refuses a class with a field of a class of a conflicting purpose (it sees names in field types only); the filter catches what it cannot, such as factory-created and `type="..."` elements.

## ResourceManager API

| Call | Notes |
|------|-------|
| `Load<T>(path)` / `LoadAsync<T>(path)` | `T` derives from `IResource`; cached by path; returns `ResourceHandle<T>` (async: `Task<ResourceHandle<T>>`) |
| `LoadSerialized<T>(path)` / `LoadSerializedAsync<T>(path)` | `T` is a `BE_CLASS` type; opened with `OpenDeserializer` (XML or binary, picked by the file extension), returned **by value** (default-constructed when the file does not load) |
| `LoadSerializedPart<T>(path, part)` / `LoadSerializedPartAsync<T>` | one part of a `*.asset.xml` (or `*.asset.bin`) file, `Optional<T>` (empty when the file does not open or the part or the object is absent); see "Asset parts" |
| `RegisterLoader(loader)` | rarely needed, see below |
| `ClearCache()` | releases every cached resource |
| `Replace(path, resource)` | `Evict` and store a resource the caller made from the new file |
| `ReloadTexture(path)` | read the file of a cached texture again into the same object, so holders follow with no call; what it held is freed at the next `Update`, after a GPU wait, because a draw of the running frame may name it (main thread only) |

`ClearCache`, `TrimCache`, `Evict` and `Replace` wait for the GPU before they destroy a resource (main thread only).

```cpp
Task<void> LoadAssets() {
    auto& rm = CoreManager::GetResourceManager();
    auto xml = co_await rm.LoadAsync<XmlResource>("config/app.xml");
    if (xml && xml->GetState() == ResourceState::Loaded) {
        // use xml->GetRoot()
    }
}
```

## Background requests

`Request<T>(path)` gives an `AsyncHandle<T>`, which leaves `IsLoading()` only in `ResourceManager::Update()` (`CoreManager`, every frame before the logic). **The frame it does so in depends on the machine, so app rules and replays must not branch on it.** Main thread only. A `Load` of a pending path does not wait: its object wins. A load is an `IResourceLoadJob` (`Decode` on the pool, `Finish` on the main thread); `<assets uploadKBPerFrame>` of `ApplicationConfig.xml` bounds what a frame finishes.

A `SpriteRendererComponent` with `loadInBackground` requests its texture and fills its box with `<assets><placeholder r g b a/>` until it is delivered (a sheared box draws nothing). `SetTexture`, a new path and a detach drop the request.

## Asset groups

`GetGroup(name)` preloads a named list through `Request`'s queue (`AssetGroup`: progress, counts, memory) and holds what it loaded; a preload lists its textures itself, because what a document or a material loads lazily is not followed. `ReleaseGroup` empties it, and the next `Update` waits for the GPU once and then drops from the cache what no handle and no other group holds; a pending load that only released groups asked for is cancelled (a direct `Request` of the path keeps it).

## Memory budget

`<assets budgetMB>` (`AssetSettings`; 0, the engine's desktop config, is no budget; the web and phone configs set one) bounds the sum of `GetMemoryUsage()` over the cache: `Update` drops the least recently looked up or stored resources that only the cache holds. **So whoever needs a resource to stay holds a handle**, never a raw pointer into the cache; a dropped path loads again at its next use. The trim runs only after a store, a release or new settings, so dropping a handle alone frees nothing until then; what is held may exceed the budget, with one warning.

## Load statistics

`GetLoadStats()` notes every load a loader made, blocking or background (a cache hit is none): `decodeMs` is the work that did not hold the main thread, `mainMs` what did (`Finish`, a blocking `Load`), and a load that loads others includes their time. The control method `asset_stats` (`AssetControl.h`) answers them with the cache against the budget and the groups; while requests are pending, `Update` sets the frame counters `Pending loads` and `Asset cache MB`.

## Adding a loader

Derive from `IResourceLoader` with `BE_CLASS(MyLoader)`, implement `CanLoad` / `LoadAsync` / `LoadSync` (see `SDL/CoreSDL/SDLTextureLoader.h`). A loader is chosen by the longest suffix of the file name that some loader accepts (`ResourceManager::FindLoaderForPath`): `ui/hud.ui.xml` asks for `.ui.xml` and then `.xml`, so a format inside XML files gets a loader of its own and `CanLoad` receives the whole suffix. **No manual registration**: the generator registers the class in `AbstractFactory<IResourceLoader>` from its `.gen.hpp`, and `ResourceManager::Initialize()` creates and registers every registered type. Include the `.gen.hpp` in the loader's own `.cpp`, and make sure its directory is in `reflection_targets.json`.

`LoadAsync` should leave the calling thread (`co_await SwitchToBackground()`, `TaskSystem/Awaitables.h`). A texture loader's does not, because it uploads: `Request` is their background form (`SDL/CoreSDL/ImageLoadJob.h`).

For `Request` the default job runs `LoadSync` in `Finish`, one such load per frame: override `LoadsOnAnyThread()` when `LoadSync` is safe on the pool, or `MakeLoadJob` to split decode from upload.

## Thread Safety

- Overlapping loads of a path may both read the file, and the first stored wins: `GetOrPut` hands every caller that one object. No caller waits for a load in flight, so a `Load` on the main thread cannot deadlock on one.
- `ResourceCache` takes shared locks for reads and an exclusive lock for `Put()` / `GetOrPut()` / `Clear()`. A holder that keeps a texture for a path (`UISprite`, `ParticleEmitterComponent`, the Sprite Library) notices an `Evict` by asking `Holds(path, handle)` and loads the path again; a handle given out stays valid but is the old picture.
- Resources are immutable after loading, so concurrent reads are safe. The one exception is `ReloadTexture`, on the main thread: it changes the size, levels and native handle of a texture, so another thread must not read those while it may run. The reference count is atomic (`IResource` derives from `RefCountedAtomic`): readers copy the same pointer out of the cache under a shared lock. The `IntrusivePtr<T>` of a resource is atomic by its counter: there is no conversion.
- The `*Async` calls copy the path before they return, so a temporary string is safe as the argument.
- `LoadAsync` leaves the calling thread only where the loader does (not for textures).
- Tests that call `LoadAsync` must run it through `CoreManager::GetTaskManager().Run(...)` and wait on the handle (`.claude/rules/tests-module.md`).

## Best Practices

**DO**
- `Request<T>()` for what may arrive later (a loading screen, a picture with a placeholder); check `IsReady()`, or `if (handle)` and `GetState()` after a `Load`.
- `LoadSerialized<T>()` for configuration-like objects.
- Create a loader for each new asset type.
- Hold `ResourceHandle<T>` / `IntrusivePtr`, not raw pointers.

**DON'T**
- Call sync `Load()` on the main thread during gameplay: `Request` it.
- Load the same path repeatedly: the cache already deduplicates.
- Create circular resource dependencies.
- Log with format arguments directly: `LOG_ERROR("Failed {}", path)`.

## Testing

`tests/BECore/ResourceManagerTest.cpp` covers sync/async loading, cache hits, invalid paths and memory tracking; `ResourceRequestTest.cpp` the requests; `AssetGroupTest.cpp` the groups; `ResourceBudgetTest.cpp` the budget; `AssetStatsTest.cpp` the statistics and `asset_stats`; `AssetPartsTest.cpp` and `AssetPurposeTest.cpp` the parts and the filter.
