# Export/Upload

A send of export folders to the person's own builds, by the program `bagi-ci` found on the computer (`ExportUpload.{h,cpp}`, no ImGui). The engine names no address, token or service: the program is set up and signed in by the person, outside the editor. **No test runs the real program**: the launcher's tests use a stand-in script, the model's a fake launcher. The editor has one lookup of it for the upload and the sent projects, `GetBagiCi` (`src/Widgets/Artifacts/CLAUDE.md`, "Finding it"), so a test does not find it either.

## The program's contract

- `bagi-ci put [--name=N] [--engine-version=V] <export folder>...`; a folder is one with `bagi-package.txt` and one `.apk`, `.zip` or `.ipa`, as every project export is. It reads no standard input. A value from data or a person is joined to its flag, here and in the line of `export.py`: one that starts with a dash is otherwise read as an option.
- Standard error: progress lines `[k/n] <file name> <percent>%` (the name may hold spaces) and messages.
- Standard output: one line of JSON at the end, `{"ok": bool, "error"?: text, "builds": [{"path", "status": "sent" | "already" | "failed", "error"?}], "page": url | null}`. `builds` is in the order of the folders and may be shorter.
- Exit 0: all there. 1: something failed or was stopped, with the JSON. 2: no JSON, the reason is the last line of standard error.
- SIGTERM ends it cleanly, with JSON whose error is `stopped`. On Windows a cancel kills it at once, so there is none.

## The last phase of a run

"Upload to builds" (`ExportUploadChoice`, `ExportSend`, `ExportPanelModel`; `ExportUploadPhase` holds what a run was to send, what is held and what became of it) is offered only with the program found and a project open: the program names a build after its project. It is off until the person ticks it, since it is the one thing of an export that leaves the computer.

- The choice is read once from `export.json` of the editor's user folder and written when the box changes, over the file as it is then (`EditorSharedFile`, since every running editor saves it); keys it does not know are written back, and a file that does not parse means off. A file that cannot be read or written now means off until a later try succeeds (`ExportUploadChoice::Store`, also while the window is closed): a box changed meanwhile is then written, else the box takes the file's value.
- Whether a run sends is taken at its start. All targets are made first, then one `put` takes the folders of those that succeeded, named by `name` of `project.xml` and this engine's version. It is the same run: one job, `running`, Cancel stops it.
- **Nothing is sent after a cancel**, also one that came too late to stop the last target.
- A run whose send did not take everything failed, though its packages are there to open and run. The report's `builds` are matched to the folders by order; one it does not name was not sent, with the report's `error`, and without a report the last line written is the reason.
- The page's address is a program's text: `export.openPage` hands the system only `http://` and `https://`.
- The send's lines go to `export-upload.log`, so `export.log` still holds the last target's.

## A send of its own

`export.upload` sends the packages of the window's last run, all or the one of a platform; folders of `dist/` found otherwise are not results. It is an operation like a run (`ExportPanelModel::SendAlone`): a new job, `running`, the same progress, cancel and report, one operation at a time. Its end is the send's alone, whatever targets of the run failed.

## A package older than the files

- A run takes `ExportInputStamp` before its first process, and every send compares it, the run's own too: what was saved, added, removed or renamed since is not in the packages. A file the stamp should cover and does not is a silent send of an old package, so a new input of an export is added to `ExportInputStamp.cpp`.
- The stamp is of the files and not of the package's time, so no clock of the package is trusted; `dist/` is outside it.
- A stale send starts nothing and makes no job: it is held, `staleUpload` says why, and `export.uploadAnyway` sends what was held. A run or another send forgets it. A held send of a run ends the run as failed, like any send that was asked for and did not happen.

## The process

- It runs over `ChildProcess` with `errorLines`, not as the export script's process: the report has to be told apart from the messages, and both have to be read while it runs, which a file the two streams share cannot give. The lines reach the log only through `Poll`.
- Destroying a running send waits for its end, at most about the kill grace, which is why it is the short one of `ChildProcess` and not the export's.
