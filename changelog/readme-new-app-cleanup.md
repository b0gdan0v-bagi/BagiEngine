# README and NEW_APP.md for a person

- Version: 0.67.1
- Entry: readme-new-app-cleanup
- Date: 2026-12-22
- Bump: patch

## Added
- The skill `new-app` sets up a new app repository with the owner (names, identity, branches, the todo store, CI jobs). Adapt: nothing.

## Changed
- `README.md` puts the principles and the features first, without pictures or "experimental" marks.
- `NEW_APP.md` is a short guide for a person; the branch model is `tools/sync/CLAUDE.md`, "The branch model", and an app's APK jobs are in `tools/mobile/CLAUDE.md`, "Build targets". Adapt: a link to `NEW_APP.md`, section 1, points to `engine/tools/sync/CLAUDE.md`, "The branch model".
- The README of a new app no longer lists the four `git config` commands of the commit identity.
