# An app can send, list and get artifacts of its own kinds through bagi-ci

- Version: 1.125.0
- Entry: artifacts-any-kind
- Date: 2026-12-31
- Bump: minor

## Added
- `ArtifactList`, `ArtifactPut` and `ArtifactGet` (`src/Widgets/Artifacts/`, only with the editor): an app's module lists, sends and gets what it names a kind for, with progress, cancel and a note, and without an open project.

## Changed
- The editor says "artifacts" where it said "builds": **Send project to artifacts...**, **In artifacts** and **Upload to artifacts**. The ids of the commands are the same.
