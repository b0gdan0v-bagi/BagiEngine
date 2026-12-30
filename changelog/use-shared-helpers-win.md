# The editor uses the shared helpers, and refuses Windows device names

- Version: 1.110.3
- Entry: use-shared-helpers-win
- Date: 2026-12-30
- Bump: patch

## Changed
- A Windows device name (`con`, `aux`, `com1`, ...) is refused as the name of a layout, a sprite, an art set or preset, an atlas group and a renamed or imported asset, on every system. Adapt: rename such a file.
- Editor control methods read an optional parameter that is null as one that is left out. Adapt: nothing to do.
- `TakeEnvironmentVariable` answers in UTF-8 on Windows too, and an empty variable is one that is not set. Adapt: nothing to do.
- The Todo tab takes the home folder from `USERPROFILE` on Windows, as the todo CLI does, even when `HOME` is set. Adapt: nothing to do.
