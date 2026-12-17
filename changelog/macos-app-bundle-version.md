# macOS app zip: CFBundleVersion is the dotted engine version, so the site refuses demo-macos (422)

- Version: 0.52.8
- Entry: macos-app-bundle-version
- Date: 2026-12-17
- Bump: patch

## Changed
- The `Info.plist` of a macOS app (`export.py build --app`, with or without `--game`) has the commit count of HEAD (`git rev-list --count`) in `CFBundleVersion`, of the game's repository for a game's app and of the engine's for the editor, as the APK's version code; `CFBundleShortVersionString` stays the engine version. The site orders a page's apps by `CFBundleVersion` and refused the dotted one (422), so `app_target.py --publish` can now reach the page. Outside a git checkout it is 1. Adapt: nothing; a game publishes its app from a git checkout.
