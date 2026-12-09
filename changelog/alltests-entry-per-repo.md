# alltests: a game's failure reopens the engine's entry of the same name (ids carry no repository)

- Version: 0.45.3
- Entry: alltests-entry-per-repo
- Date: 2026-12-09
- Bump: patch

## Changed
- `tools/alltests/alltests.py` names the todo entry of a failing test `alltests-<area>-<test>` outside the engine's area, so a game's failure no longer reopens or edits the engine's entry of the same test; an entry of a foreign area is never edited (a draft is written instead). Adapt: an open `alltests-<test>` entry a game filed before stays as it is; close it by hand once the new one exists.
