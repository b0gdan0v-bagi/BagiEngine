# Control API: a closed connection cannot open an edit group

- Version: 1.86.4
- Entry: edit-group-gate-mac
- Date: 2026-12-27
- Bump: patch

## Changed
- Control API: an `edit_begin` that runs after its connection has closed is refused as `no_client`. It used to open a group that nobody owned and that kept the other clients from writing to the scene.
