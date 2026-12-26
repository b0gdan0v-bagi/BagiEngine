# Editor: an app has little say in its editor's layout: places, sizes, open state, pinned tabs and the chat column of its workspace

- Version: 1.75.0
- Entry: editor-workspace-left-turns
- Date: 2026-12-26
- Bump: minor

## Added
- `config/EditorWorkspaces.xml` says how an app's editor is laid out: per panel its place (a right column and a window of its own included), open or closed, in front, and per workspace the sizes, the chat column and the pinned tabs (`<pins>`). `docs/guide/editor.md`, section 1; an agent finds it in the guide topic `panels`.
- `view.movePanelRight` and a button in the panel's header put a panel into the right column; `editor_panels` answers the layout.

## Changed
- A workspace file is now applied as it is written. `leftWidth`, `rightWidth` and `centerBottomHeight` take effect; `slot="Right"` is the right column and no longer a place under the Viewport; of two `Left` panels one is open and the other waits closed behind it. Adapt: look at the app's editor once and correct its `EditorWorkspaces.xml`; name the Viewport in each workspace, one that does not closes it.
- **Reset to Defaults** gives the workspace of `EditorConfig::workspace` instead of the engine's start layout. Adapt: nothing, unless the app names a workspace it does not want to start in.
