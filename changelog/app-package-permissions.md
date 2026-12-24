# Packages: an app declares its permissions, usage texts and Java

- Version: 1.30.0
- Entry: app-package-permissions
- Date: 2026-12-24
- Bump: minor

## Added
- `permissions.json` in an app's root declares Android permissions and features for the APK and Apple usage texts for the macOS apps (`NEW_APP.md`, "Permissions and usage texts"). Without the file a package is as before.
- Java sources below an app's `mobile/android/java/` are compiled into its APK.
