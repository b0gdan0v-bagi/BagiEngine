# Agents: a new version of an asset over the old one, restore points of a project, and changes kept without asking

- Version: 1.84.0
- Entry: agent-asset-iteration
- Date: 2026-12-27
- Bump: minor

## Added
- **Keep all** keeps every waiting change of an agent at once, the files it made or deleted included. **Keep agent changes without asking** (Preferences > General, or above the cards) keeps each one as it appears and lists it; only a person can turn it on.
- Restore points of a project folder, without git: at the open, after each call of an agent that changed a file and after a save. The tab **Project files** of the History panel, or `project_history` and `project_restore`, bring back all files or some. They lie in `.bagi-backup/history`, up to 2 GiB.
- `asset_import` with `replace` puts a new version over a file, and what uses the file takes it. A file that no agent made needs the person's word. It also takes several files or a folder in one call.
- `viewport_screenshot` from a given camera or framing a node, optionally without the UI, with no change of the scene; and a strip of frames of the playing app in one picture.
- The folder `sources` of a project, for the scripts and `.blend` files that assets are made from: an export leaves it out.
- `guide` takes a recipe by its title as well as by its id.
