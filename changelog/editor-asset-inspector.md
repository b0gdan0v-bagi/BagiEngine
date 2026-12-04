# Editor: a double click on an asset in the Asset Browser opens nothing: there is no inspector window per asset

- Version: 0.36.4
- Entry: editor-asset-inspector
- Date: 2026-12-04
- Bump: patch

## Added
- A double click in the Asset Browser opens a dockable window of that asset, one per file; a second double click raises it. Every window shows the path, the kind and the content files that name the asset. A config is edited there, in the same session as in the Config Editor; textures, sounds, fonts and UI documents are shown. A node file has only the common part so far; the scene file shows the Scene Editor.
- `AssetInspectorRegistry`: a game registers an inspector for an asset kind or a file name suffix of its own (`src/Widgets/AssetInspector/CLAUDE.md`). `AddAssetExtension` lists a game's own extension in the Asset Browser.
- Control methods `asset_open` and `asset_inspectors`.

## Changed
- A game with its own `WidgetsConfig.xml` adds `<widget type="AssetInspectorWidget"/>` after `ImGuiWidget`, the Config Editor and the Asset Browser; without the line a double click opens nothing and `asset_open` is an unknown method.
