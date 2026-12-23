# Editor: workspaces of an app

- Version: 1.16.0
- Entry: editor-app-workspaces
- Date: 2026-12-23
- Bump: minor

## Added
- An app declares editor workspaces in `config/EditorWorkspaces.xml`: a name, the sizes, the open panels and their slots, the panels of its documents too. Each gets a toolbar button, a palette row and an `editor_command` id `workspace.app.<name>`; `workspace` of `EditorConfig.xml` may name one for the first start.
- `IAppDocumentTool::OnWheel()`: the tool of a document can take the wheel over the Viewport.

## Changed
- The toolbar shows the buttons of an app's workspaces in the slot `appWorkspaces` of `MainToolbarPanel.xml`. Adapt: an app with its own `MainToolbarPanel.xml` adds that slot to get the buttons.
