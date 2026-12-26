# Hot reload: a new config, a texture, a screen and a node file are taken in while the app runs

- Version: 1.3.0
- Entry: hot-reload
- Date: 2026-12-22
- Bump: minor

## Added
- A new config file is loaded while the engine watches the `config` folder; `ConfigEvents::ConfigChangedEvent` comes with the new cause `Added`.
- A changed image of `assets` is read into the same texture, so every holder shows the new picture (`ResourceManager::ReloadTexture`, `TextureHotReload`). An image that does not load keeps the old picture.
- A changed `.ui.xml`, `.ui.html` or linked style sheet under `assets` rebuilds the canvases that show it, in the editor and in a development build, with `UIVars` untouched (`UIDocumentHotReload`). A screen that does not load keeps the old one.
- `ResourceManager::LoadUncached`, `UICanvasComponent::GetDocument` and `PlaySession::IsStopping`.

## Changed
- A saved screen shows at once where the file is watched. What code set on the elements of a screen file is lost at that rebuild: an app that fills elements from code fills them again.
- Experimental: a changed node file also reaches the instances while the app plays, in a build with the editor; `ScenesWillRestoreEvent` and `ScenesRestoredEvent` are then sent without a Stop. Adapt: drop pointers into the scenes at `ScenesWillRestoreEvent` and look them up again at `ScenesRestoredEvent` also during a Play; `PlaySession::IsStopping()` tells a Stop apart.
