# Projects: a project folder can be sent from the editor and opened in the editor on another computer

- Version: 1.81.0
- Entry: project-builds-transfer
- Date: 2026-12-26
- Bump: minor

## Added
- **File > Send project to builds...** sends the saved files of the open project, with a note, through the program `bagi-ci`; exports, `.env` files and the signing key do not travel. Without `bagi-ci` the row is off and says why.
- The dialog of the projects lists those of this computer and those sent to the builds. One click downloads a sent one into a new folder and opens it; nothing is ever written over.
- Each project says where it stands against the builds: same, newer in builds, changed here, or both. Nothing is merged by itself.
- An agent has the same rows: `project.lists`, `project.fetch`, `project.send` (guide topic `format`).

## Changed
- **File > Open project...** opens this dialog; the system's folder dialog is behind its **Open folder...** button. `project.open` with a folder as argument works as before.
