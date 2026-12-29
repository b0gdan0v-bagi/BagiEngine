# Changelog: an app can keep a changelog and a version of its own

- Version: 1.89.0
- Entry: app-changelog-version
- Date: 2026-12-28
- Bump: minor

## Added
- An app turns on a changelog of its own with one file, `changelog/version.txt`: the changelog tool, the merge of an entry and a check in the app's tests then work for it as for the engine. How: `tools/changelog/CLAUDE.md`, "An app's changelog".
- The macOS and Windows packages of such an app show its version and carry `CHANGELOG.md`; on macOS the version of the engine stays in `BagiEngineVersion`. Web pages and APKs carry neither yet.
- `FindAppRelease` (`BECore/FileSystem/AppRelease.h`) gives the running app its version and the path of its changelog.
