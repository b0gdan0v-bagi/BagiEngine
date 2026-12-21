# An Android APK with the editor

- Version: 0.65.4
- Entry: editor-android-build
- Date: 2026-12-21
- Bump: patch

## Added
- The preset `android-editor` (`android-release` with the editor panels): the app starts in Editor mode. `BE_WITH_EDITOR=ON` is accepted for a mobile build, which has the editor only with it.
- `tools/mobile/apk_target.py --editor` packs that build as `<package>.editor` with the label `<Target> Editor`, so it installs beside the player APK. `NEW_APP.md` says which jobs an app adds to its `pipelines.toml`.
- `EditorHostKind::Phone`: the commands a phone cannot run are not offered, and Android's Back acts as Esc in a popup.
- Content edits made on the phone are kept in the app's storage between runs, with a warning when they were made on another build (`SetFolderEditLayer` in `BECore/FileSystem/EditLayer.h`).

## Changed
- Under the Touch size profile the editor's work area keeps inside the window's safe area as well as above the on-screen keyboard.
