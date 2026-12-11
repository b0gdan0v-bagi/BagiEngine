# Game content roots: registry, cook and verify, typed editing in the Config Editor

- Version: 0.45.31
- Entry: content-root-cook-typed-edit
- Date: 2026-12-11
- Bump: patch

## Added
- `ContentRoot` and its registry (`BECore/Cook/ContentRoot.h`): a game registers a content root outside `config/` (a folder of documents whose type comes from the folder, not the file stem) with a folder-to-type map; `ContentRootRead` reads its documents strictly.
- `--cook` cooks the documents of a registered root into the pack under `layer<k>/<mount>`, and `--cook-verify` reads them back and compares them.
- `ConfigManager::LoadContentRoots`: a release build loads the cooked `.bin` of a root, a dev build the XML, with the same content either way.
- The Config Editor lists and edits the documents of a content root as reflected objects (typed fields, lists).
- `Games/CLAUDE.md`: the page of the game contract says how a game registers a content root.
