# Export: the macOS app of an editor for Intel, and with a name of its own

- Version: 1.87.0
- Entry: export-mac-arch-and-name
- Date: 2026-12-27
- Bump: minor

## Added
- `export.py build --app --arch arm64|x86_64` picks the processor of a macOS app; `arm64` stays the default. An `x86_64` app was tried under Rosetta only, not on an Intel Mac.
- An app can name its editor's macOS app and give it a bundle id, in `macos/editor.json`. Without the file it stays `BagiEngine.app`.

## Changed
- The editor app of an app keeps its files in a folder of its own, `<program> Editor`, instead of sharing `Player` with the plain editor: edits saved in the old folder are not read by the new build.
- The zip of an app that the downloaded macOS editor exports is named after the processor of that editor.
