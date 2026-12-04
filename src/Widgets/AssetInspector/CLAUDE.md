# Asset inspectors

The window of one asset. Editor only: the folder is in `BE_EDITOR_WIDGET_FOLDERS` (`cmake/BagiEngine.cmake`). The host and the registry use no ImGui and are tested without it (`AssetInspectorHostTest`, `AssetInspectorRegistryTest`; `tests/BECore/AssetInspectorProbe.h` fakes an inspector).

## The inspector

`AssetInspector.h` is the contract: `IAssetInspector` is what one window shows below its common part, made per window from an `AssetInspectorContext` (the virtual path, the kind, the file system). Whatever it takes, its destructor gives back.

## The registry

`AssetInspectorRegistry` says which type a file gets. A type is an id, an `AssetKind` or a file name suffix (`.deck.json`), and a factory.

- **Lookup:** the longest suffix the file name ends in (ASCII case ignored) wins over the kind. Of two registrations for the same suffix or the same kind the later wins, and a registered one wins over a built-in, so a game replaces the engine's. A file no type takes has a window with the common part alone.
- **Built-in types** are added by one function in `AssetInspectorRegistry.cpp` that the first lookup calls (a static initializer in a file nothing refers to is dropped by the linker).
- **A game's kind of file** is registered from a static initializer or at start-up, under `#if BE_WITH_EDITOR`, in a module that links `RuntimeModule`; the translation unit must be linked in, as for a field drawer (`src/Widgets/FieldDrawers/CLAUDE.md`, "A game's drawer"):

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

- **`Open`** takes exactly a path the asset catalog lists, which is made again on the call: a text from a client is compared with the listed files and never interned before it matched one. It answers opened, raised, a scene file (no window: the one scene file holds every scene, so the caller shows the Scene Editor) or a refusal with a sentence.
- **The common part** (the real file and the users of `FindAssetReferences`) is read on open and by `CheckReferences`, never per frame, because it reads every content source.
- **`Close` only marks.** `ApplyPending`, between two frames, destroys: the draw data of the frame in which a window closed still names the textures of its inspector. An `Open` before that brings the window back with its inspector.
