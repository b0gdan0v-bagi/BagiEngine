# Two open editors keep each other's settings and waiting todo entries

- Version: 1.90.2
- Entry: two-editors-user-files
- Date: 2026-12-28
- Bump: patch

## Changed
- Two running editors no longer overwrite each other's `todo-outbox.json`, `preferences.json`, `hotkeys.json` and `panels.json`: each change is made under a lock file (`<name>.lock`) on the file as it is then. Before, entries waiting for the todo store and changed shortcuts were lost.
- A waiting todo entry is sent by one editor at a time, so it is no longer filed twice.
- A running editor does not take the other one's settings; the next start reads both.
