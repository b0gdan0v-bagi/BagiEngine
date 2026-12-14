# Projects

The editor's "New game" dialog: a project made from a template, without an agent or a console. Editor only (`.claude/rules/widgets-module.md`). `config/panels/NewGamePanel.xml` over `NewGamePanelModel` (no ImGui), a `Dialogs` host; File > New game... (`project.new`).

- **Offered only with something to copy:** `project.*` is unavailable without a `templates/` folder below a content root (`ProjectTemplateFolders`, `IsEditorCommandAvailable`) and in a browser, which has one project and no second program. So the menu item, the palette and the panel's model are all absent there. Today `tools/player` alone ships templates; what a template is: `tools/player/CLAUDE.md`, "Templates".
- **Another project is another process.** The project folder is mounted before the application starts, so "Open after creating" starts this program with `--editor --project=<folder>` and no other flag of the current run (`StartDetachedProgram`; a `ChildProcess` would die with this one). This program quits only when it had no project open, so no unsaved document is ever dropped without a question.
- **The folder** is suggested as `Bagi/<name>` in the person's documents and follows the name until the person writes another. The system dialog picks either the project's own folder (an empty one) or the folder to put it in. Its answer may come on any thread and after the model is gone, so it goes to a `FolderMailbox` that the dialog holds too.
- **A refusal stays in the dialog.** When the project was made and only the start failed, the message says where it is: a second Create of the same folder is refused.

Tests: `NewProjectPanelTest` (the model, with a fake launcher and folder dialog) and the "new game dialog" case of `BagiPlayerControlSmoke`. Not covered: the system folder dialog and the program that opens.
