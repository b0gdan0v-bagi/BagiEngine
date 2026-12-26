# Editor: a new look: viewport and agent chat, tabs on the left

- Version: 1.54.0
- Entry: editor-new-look
- Date: 2026-12-26
- Bump: minor

## Added
- Editor: tabs at the left edge open the panels, and **All** lists every panel with a line on what it does and a pin. A panel stands on the left, under the Viewport or in a window of its own.
- Editor: one search (`Ctrl+K`) over files, scenes, nodes, panels and commands.
- Editor: an agent's changes stand in cards with **Keep** and **Revert**, with teal marks in the hierarchy, the inspector, the Viewport and Files until they are decided. The selected node or file goes with the next message of an agent's chat.
- Control API and the editor's MCP: `editor_changes` and `editor_change_settle`; `editor_panels` also answers `places`; the commands `file.saveAll`, `view.allPanels`, `view.movePanelLeft`, `view.movePanelBottom`, `view.movePanelWindow`, `view.pinPanel`, `view.unpinPanel` and `sceneEditor.selectNode`.
- `AppLifecycle`: `SetLeaveGuard`, `RemoveLeaveGuard`, `OfferLeave` and `RequestQuit`, for an owner of unsaved work to hold back a person's quit. `ScenePick::PickStack`: every node under a point.

## Changed
- Editor: it starts with the Viewport and the column of the agent's chats; the buttons of the workspaces are gone from the toolbar (the search has a row for each, and the workspaces of an app keep their buttons). A stored arrangement is not carried over, which a note says once, and a layout saved by an older version is refused.
- Editor: one top row holds the menus, the scene switcher, Undo, Save, the search and Play. An app with its own `MainToolbarPanel.xml` adds the slot `sceneSwitcher` to get the switcher.
- Editor: the Files panel is one tree of all content, and edits a config or the sprites of a picture under it. The tools of the Viewport are one row, whose end moves into a `...` menu when it is narrow.
- Editor: violet marks what is the person's and teal what is an agent's; the hierarchy and the inspector are one panel.
- Editor: Quit with unsaved edits asks first.
- Editor: a click on the preview of a sprite no longer sets its rectangle to zero.
- Editor: in the Viewport a repeated click at the same spot reaches the node below, and Move drags a node by its body.
