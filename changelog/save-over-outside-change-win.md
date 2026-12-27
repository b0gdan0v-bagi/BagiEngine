# A save no longer writes over a change made outside

- Version: 1.88.0
- Entry: save-over-outside-change-win
- Date: 2026-12-27
- Bump: minor

## Added
- `ConfigManager::GetConfigDiskState()` and `CheckSave()`: whether a config's file still holds what its cached document reflects. `SaveConfigOverDisk()` writes over it on purpose.
- `SceneSaveMode` of `SaveSceneToConfig()`: `Compare` (the default) or `Overwrite`.
- `TextureLibrary::FollowConfig()`, `GetReadCount()` and `SaveOverDisk()`: the engine's sprite library reads its file again when it changes.
- `IAppDocument::GetDocumentFiles()`: the files compared before an app document is saved. The default is `GetDocumentPath()`; a document of several files overrides it.
- The Scene Editor, the sprite library and an app document offer to reload from disk or to save over it when their file changed outside.

## Changed
- `ConfigManager::SaveConfig()`, a scene save, `TextureLibrary::Save()` and the save of an app document are refused, with nothing written, when the file changed on disk since it was read.
- `doc_save` and Save All report edits that a reload dropped instead of answering success.
- Field help and particle preset saves keep the entries another writer added.
- Loaded documents of the content roots are read again when their file changes.
