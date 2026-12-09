# tools/webedit

Takes the edits made in a browser editor (a page of a web build) to a checkout of the game. Standard library only, Python 3.10+. The page keeps its edits in the browser and exports them as one zip (the **edits package**); `apply_edits.py` puts that zip into the repository. This file is the contract of the package: the writer in the page (stages 2 to 4 of `web-editor-authoring`) and the tool follow it, and `edits_package.py` is the reference. Tests: `python3 -m unittest discover tools/webedit/tests` from the engine root (`edits_fixtures.py` puts `tools/webedit` on `sys.path`).

| File | Purpose |
|------|---------|
| `edits_package.py` | the format: `read_package` (checks everything, returns `Package`), `write_package` (deterministic), `check_path`, `PackageError` |
| `tests/` | `edits_fixtures.py` builds zips by hand with `zipfile` for the shapes the writer refuses |

## The package

A zip with the entries `manifest.json` and one `files/<path>` per file of the manifest, nothing else (a folder entry under `files/` is allowed). Entries are stored or deflated; an encrypted entry, another method, a link (unix mode in the external attributes) or a duplicate name is refused. The writer is deterministic (sorted entries, stored, the time 1980-01-01, unix creator, mode 0644), so the same edits give the same bytes; the reader accepts any order.

`<path>` is relative to the **content root of the game** and uses `/`: its first name is `config` or `assets` and at least one more follows (`config/SceneConfig.xml`, `assets/sprites/a.png`; the overlay folder of the engine's content layer, `FileSystem/CLAUDE.md` "Content overlay", is exactly this shape). It is the rule of `IsConfinedVirtualPath` plus what a Windows checkout adds: no empty, `.` or `..` name, no NUL, no control character, no `\`, no `:`, no name of dots and spaces or ending in one (Windows drops it, so `a.` would be the file `a`). Two paths equal when case is folded are refused, and so is a path that is a folder of another: a checkout on a case-insensitive disk would merge the first and cannot hold the second.

`manifest.json` (UTF-8, at most 4 MiB, a duplicate key and `NaN` refused, every key typed; an unknown key is refused so that a later extension changes `format` instead of being dropped by an old reader):

| Key | |
|-----|---|
| `format` | `1` |
| `game` | `[A-Za-z0-9_]+`, the `game` of the page's `manifest.json` (`tools/web/package.py`); the tool refuses a zip of another game |
| `page` | optional text for the report (where the edits were made), at most 1000 characters, no control character: it is printed |
| `commits` | optional `{"engine": sha, "game": sha}`, each 7 to 64 lower-case hex digits, copied from the page's `manifest.json`; the game commit is the base the edits were made on |
| `contentVersion` | the page's `kContentVersion`, an integer |
| `files` | `{path: {"size": n, "sha256": hex}}` |
| `deleted` | list of paths; none of them is in `files` |

Limits (module constants of `edits_package.py`): 5000 files, 64 MiB a file, 256 MiB together. They are checked from the declared sizes (the manifest's and the zip's, which must agree) before any entry is read, and again while it is read: an entry is read at most as far as the manifest says, so a header that lies about its size is stopped by the read, not by the header. The zip is input nobody trusts: nothing is written by anyone until `read_package` has returned.

`write_package` runs the reader's checks on the manifest it makes, so it never produces what `read_package` refuses.
