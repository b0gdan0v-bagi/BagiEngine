# macOS: a downloadable .app of a game

- Version: 0.50.10
- Entry: macos-game-app
- Date: 2026-12-14
- Bump: patch

## Added
- `export.py --app --game` makes a game's macOS app (`<Target>.app` and `<Target>-macos-arm64.zip`): Metal renderer, cooked
  config and shaders, ad-hoc signature. A game's icon is `macos/AppIcon.icns` in its root.
- A game's app bundle writes into its own per-user folder, `BagiEngine/<executable>`.
- ctest `BagiDemoAppSmoke` (macOS, label `extended`).

## Changed
- The editor's macOS app has an icon.
- The `desktop.macos` CI job hands on the zip of `BagiDemo.app` instead of a bare folder.
- `PackageUserDirectory` takes the application name, the editor's by default.
