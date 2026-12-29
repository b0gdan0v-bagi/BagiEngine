# Agents may throw away a waiting todo entry again

- Version: 1.92.15
- Entry: bugs-win2
- Merge: 2
- Date: 2026-12-29
- Bump: patch

## Changed
- `todo.discard` is open to an agent (`editor_command`) again, as `todo.sendNow` is: the ban of 1.92.6 is taken back.
