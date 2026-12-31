# Artifacts

The editor's side of `bagi-ci`, the program that keeps a person's artifacts, the files and folders they sent (it is not part of the engine; the engine names no address and no token: the program holds both). No ImGui. The person installs it and signs it in.

- **Finding it** (`BagiCi.h`): `BAGI_CI`, when set, is the path of the program (no file there: no program); else `PATH` and the usual install folders. Looked for once per run. It is the one lookup, of the projects and of the export's upload (`Export/Upload`). A test uses `SetBagiCiForTests`; `BagiEngineTests` sets "no program" for the whole program and nothing brings the lookup back. No test and no smoke runs the real program.
- **Kinds:** the program's words, `app`, `project`, `run` and `experiment`. The engine names only the first two (`BagiCiKinds`); a caller gives another as a `PoolString` (`IsBagiCiKind`). The `kind` and `platform` of a row are the server's text: they may be words the editor does not know, and are never interned.
- **Commands** (`BagiCi.h`; the command `builds` and the JSON key `builds` mean artifacts of every kind):
  - `builds --kind <kind> [--project=<name>] --json`. Without `--kind` the program answers only `app` and `project`, so one is always given.
  - `put [--name=] [--engine-version=] [--content-version=] <paths> [--note=]`. An app goes by its bare path, every other kind by `--<kind>=<path>`: the editor relies on the flag being the kind's name.
  - `get [--kind=<kind>] --into=<path> [--build=<id>] -- <project>`, no `--kind` for a project, the program's default. `<path>` must not exist and its parent must: the program downloads beside it and renames at the end, so no half download is ever seen.
- **Answers:** one line of JSON on standard output, `{"ok", "error"?, ...}` with exit 0 (all done) or 1 (not all, the reason in `error`); a failure before that (exit 2, also an unknown kind) says why in the last line of standard error. The text is untrusted: a wrong shape is refused whole with a sentence. A `get` names what it made as `path`.
- **The `put` report** (`ParseBagiCiPutReport`): `{"ok", "error"?, "builds": [{"path", "status": "sent" | "already" | "failed", "error"?}], "page"}`, the rows in the order of the paths, maybe fewer, `page` a URL or `null`; a row that is sent or already there holds every key of a `builds` row. A row's own status and `error` count; the root `error` only counts for what no row names, and `builds` is empty when it failed or was stopped before the first item.
- **An older program** knows the kinds `app` and `project` only: it ends a list of another kind, a `get --kind` and a `put --run` or `--experiment` with exit 2, and its `get` prints `folder` without `path`. Projects and the export's upload work with it.
- **Progress:** lines `[k/n] <name> <percent>%` on standard error. A put of a project or a run counts twice, with the name `packing` and then with the zip's; a put of an app or an experiment counts once. A get is one count: `[1/2] <file>`, then `[2/2] unpacking` for a folder; `[1/1] <file>` for an experiment. `BagiCiProgress::packing` is true until the first progress line, whatever the command. Beyond the word `packing` only the numbers are read, since a name may be garbled by a Windows code page.
- **Running** (`BagiCiRunner.h`): one command per runner, polled, never blocking. Only its end wakes a sleeping loop, so whoever shows the progress keeps drawing while the command runs. A cancel on POSIX lets the program clean up; on Windows it is killed and may leave a `.bagi-get-*` folder beside the target.

## The jobs: what an app's module uses

`ArtifactList`, `ArtifactPut` and `ArtifactGet` (one `ArtifactJob` each) need no project folder and no panel. The folder is in editor builds alone, so an app includes `<Widgets/Artifacts/...>` under `#if BE_WITH_EDITOR`. A test gives each job its own `IBagiCiRunner`.

- `Start(GetBagiCi(), request)`, on the main thread; a refusal is a sentence and nothing runs. A put sends one item; the paths of a put and of a get are absolute.
- **Poll every frame and keep frames coming** (`FrameDemand::WakeAt`) while `IsRunning()`: a line of progress wakes no sleeping loop. Destroying a running job ends the command and waits for it.
- **Cancel** only asks. A put the server took, or a get that left something at `into`, is still a success, with `IsCancelAsked()` for a caller that must not act on it; every other end of a put or a get says cancelled.
- **The name** of a put is the project it is filed under. Left out, the program reads it from `project.xml` or takes one of its own for the kind, so give it for data that has no `project.xml`.
