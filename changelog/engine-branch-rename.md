# The engine branch of an app is an app branch

- Version: 0.69.0
- Entry: engine-branch-rename
- Date: 2026-12-22
- Bump: minor

## Breaking
- `/sync merge-games` is `/sync merge-apps`. Adapt: say `/sync merge-apps`; an app's own docs that name `merge-games` are changed with it.
- `pc_sync.py status --json` (and `fetch`, `follow`, `take`, `advance`, `adopt`) says `app_branches` for `game_branches`, `app` for `game` in a submodule row and `mode` `app` for `game`. Adapt: read the new keys.
- The docs and the skill `sync` call the `<area>/<user>/<pc>` branch of the engine an app branch; `CI/scripts/check_removed_names.py` refuses "game branch", `merge-games` and `game_branches`. Adapt: write "app branch" in an app's docs; the `game` area row of `todo-project.md` is still read.
