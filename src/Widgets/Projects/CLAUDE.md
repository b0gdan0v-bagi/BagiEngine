# Projects

The editor's "New app" dialog (a project made from a template, without an agent or a console) the dialog of the projects, which File > Open project... shows, and the one of File > Send project to builds.... Editor only (`.claude/rules/widgets-module.md`). Three `Dialogs` hosts, all models with no ImGui:

| Asset and model | Its commands |
|---|---|
| `NewAppPanel.xml`, `NewAppPanelModel` | `project.new*`; `project.open` with a folder, `project.open.close`, `project.lists.folder` (the system dialog) |
| `ProjectsPanel.xml`, `ProjectsPanelModel` | `project.open` with no argument, `project.fetch`, `project.lists` and its `.close`, `.refresh`, `.cancel`, `.openLocal`, `.openBuild`; on `.folder` and `project.send` it only closes |
| `SendProjectPanel.xml`, `SendProjectPanelModel` | `project.send` with a folder, or none for the open project, and its `.start`, `.cancel`, `.close` |

**The dialog of the projects opens by itself** once per run of the program (a switch of the run mode makes a new model), and only where `project.*` is offered, no project is open and a person sees the window: a headless run or an agent's test must not get a modal popup. At its start the model records the open project in the library.

- **An agent does the same with arguments** (`editor_command`; a person's button passes none, so nothing changes for them): `project.open` and `project.new.chooseFolder` take the folder instead of a dialog, and `project.new.create` takes `here` or `only` instead of the checkbox (`ProjectCreateArgs`). `project.open` and `here` never start a second program, which the agent's MCP client could not reach: the application replaces this editor (`EndEditorRequestEvent`, `.claude/rules/control-startup.md`, "Relaunch"), after the same check of the folder. Both are ending rows, so unsaved edits refuse them.

- **Offered only with something to copy:** `project.*` is unavailable without a `templates/` folder below a content root (`ProjectTemplateFolders`, `IsEditorCommandAvailable`) and in a browser, which has one project and no second program. So the menu item, the palette and both panels' models are all absent there. Today `tools/player` alone ships templates; what a template is: `tools/player/CLAUDE.md`, "Templates".
- **Another project is another process.** The project folder is mounted before the application starts, so "Open after creating" and a person's click in either dialog start this program (`ProjectOpen.h`) with `--editor --project=<folder>` and no other flag of the current run (`StartDetachedProgram`; a `ChildProcess` would die with this one). For a person's click this program quits only when it had no project open, and through `AppLifecycle::RequestQuit` (the editor asks about unsaved changes), so no unsaved document is ever dropped without a question.
- **The folder** is suggested as `Bagi/<name>` in the person's documents and follows the name until the person writes another. The system dialog picks either the project's own folder (an empty one) or the folder to put it in. Its answer may come on any thread and after the model is gone, so it goes to a `FolderMailbox` that the dialog holds too.
- **A refusal stays in the dialog.** When the project was made and only the start failed, the message says where it is: a second Create of the same folder is refused.
- **Open project checks first** (`CheckProjectOpens`, `ProjectFolder.h`), in this process: a program started on a folder it refuses would only print to a console nobody sees. The check writes nothing and leaves the migration of an older project to the program that opens it. A refusal of a row's click stays in the error line of the dialog of the projects; that of `project.open` with a folder and of "Open folder..." is a popup of its own. Either way this program stays as it was.

## The sent projects

- **A person's click opens, an agent's fetch does not.** `openBuild` starts a second program on what it brought; `project.fetch` leaves the folder in `projects.ready` for `project.open`, so it ends nothing. Both take one path, which waits for a list that is being read, so an older row never picks the version, and reads one first when the kept list does not name the project.
- **One download at a time.** It outlives the dialog and ends by `.cancel` or with the editor; a list is dropped with the dialog unless a fetch waits for it.
- A line of progress does not wake a sleeping loop, so the model asks for frames while the program runs.

- **A send takes the saved files**, so its dialog names the unsaved documents of the open project and blocks nothing on them, as an export does. An agent sends the open project only: `project.send` takes no argument from one.
- **The record of a send.** `ProjectSend` records what was sent with the files as they were before the packing; `sent` and `already` record also after a cancel that came too late. `already`: the same files were sent before, and the old record gets the new note. The server cuts a note, so `BuildBagiCiNote` cuts the person's text and keeps the version the folder came from, for which `put` has no option. `put --project=<folder> --note=<note>` answers `{"ok", "error"?, "builds": [{"path", "status": "sent" | "already" | "failed", "error"?}], "page"}`, and a row that is sent or already there holds every key of a `builds` row. A row's own status and `error` count; the root `error` only counts, and `builds` is empty when it failed or was stopped before the project.
- **One send at a time**, outliving the dialog like a download. The warning about a newer version is read from the list when the dialog opens and blocks nothing; a list that fails shows nothing.

- **The two sides are compared, never merged** (`ProjectSides.h`): the folder's record, whether its files still are the recorded ones, and the latest build of the record's project. Unchanged here under a newer build offers "Get the newer one", which is a new folder; anything else but "same" offers a send. A folder with no record, or one whose files cannot be told, is the person's own work: it shows no state, and a fetch goes beside it. Nothing is downloaded or sent without a click or a command, and no path writes into a folder that exists.

## The projects of this computer

`ProjectLibrary` (`projects.json` of the editor's user folder, so it is personal and never travels with a project) holds the folders this editor opened, fetched or sent, and nothing else about them: which sent build a folder came from is the folder's own record (`BECore/FileSystem/SentProject.h`), so it moves and is deleted with the folder. The list is those folders plus the ones directly below `Bagi/` (`ProjectFolders.h`).

A `projects.json` not readable now takes no write (`EditorLayout/UserFile.h`): the dialog says so and lists `Bagi/` alone, and `ProjectsPanelModel` records the open project later. The row of a fetch or a send that was refused is not tried again: the folder has its record, and opening it records the row.

`ProjectFetch` makes a sent build one of them: a folder that records that build is opened as it is, newer content is refused before the download, anything else goes into a new folder, never over one, since what a folder holds may be the person's own edits. It answers only after the downloaded files were read for the record (`ProjectFingerprintJob`, off the main thread), a cancel that came after the download included, so no downloaded project lacks its record. The program itself: `src/Widgets/Artifacts/CLAUDE.md`.

Tests: `ProjectsPanelTest`, `ProjectSidesTest`, `SendProjectPanelTest`, `NewProjectPanelTest` (the models, with a fake launcher and folder dialog), `EditorCommandControlTest` (the ending rows), `ProjectFolderTest` (the check) and the "new app dialog" case of `BagiPlayerControlSmoke`. Not covered: the system folder dialog and the program that opens.
