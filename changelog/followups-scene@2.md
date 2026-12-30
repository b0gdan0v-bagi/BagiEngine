# Colours behind a list cost a script nothing in a steady frame, and `null` counts as left out in two more methods

- Version: 1.120.0
- Entry: followups-scene
- Merge: 2
- Date: 2026-12-31
- Bump: minor

## Added
- `AccessCompiled()` and `AccessValue()` over a parsed `PropertyPath`: reach a value behind a list with no parsing and no allocation.
- `LoadFromNodeFileImages()`: the loader over the node file images of `CoreManager`.

## Changed
- A script that reads or writes a UI colour behind a list allocates nothing after the first access that reached it.
- `"paths": null` of the method that applies changed files and `"maxSize": null` of the screenshot method count as left out. Before, both were refused.
- `SceneManager::AddScene()` and `RemoveScene()` are `[[nodiscard]]`. Adapt: check the answer, which is false when nothing was added or removed.
