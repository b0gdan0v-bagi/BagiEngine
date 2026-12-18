# macOS apps of the engine are signed with a lasting identity

- Version: 0.53.10
- Entry: engine-mac-signing-identity
- Date: 2026-12-18
- Bump: patch

## Added
- `export.py build --app --require-identity` fails when the keychain has no signing identity; the `macos` and `editor` pipelines pass it.

## Changed
- `export.py build --app` on a Mac signs with the code signing identity "BagiEngine Mac" (another name in `BAGIENGINE_MAC_IDENTITY`, `-` for ad hoc) when the keychain has it, else ad hoc with a line that says so. An app signed ad hoc before is replaced by hand once.
