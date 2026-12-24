# tools/webedit

Takes the edits made in a browser editor (a page of a web build) to a checkout of the app. Standard library only, Python 3.10+. The page keeps its edits in the browser and exports them as one zip (the **edits package**); `apply_edits.py` puts that zip into the repository. This file is the contract of the package: the writer in the page (stages 2 to 4 of `web-editor-authoring`) and the tool follow it, and `edits_package.py` is the reference. Tests: `python3 -m unittest discover tools/webedit/tests` from the engine root (`edits_fixtures.py` puts `tools/webedit` on `sys.path`).

| File | Purpose |
|------|---------|
| `edits_package.py` | the format: `read_package` (checks everything, returns `Package`), `write_package` (deterministic), `check_path`, `PackageError` |
| `apply_edits.py` | the tool: `find_app`, `plan_changes`, `apply_plan` and `main`, the command |
| `tests/` | `edits_fixtures.py` builds zips by hand with `zipfile` for the shapes the writer refuses, and temporary git repositories; `test_apply_plan.py` runs the plan on real repositories, `test_apply_edits.py` the command (migration, report, exit codes), `test_js_writer.py` the page's writer under node: its zip against `write_package`'s byte for byte, the hashes and path rules against Python's, and the round trip into `apply_edits.main` |

## The package

A zip with the entries `manifest.json` and one `files/<path>` per file of the manifest, nothing else (a folder entry under `files/` is allowed). Entries are stored or deflated; an encrypted entry, another method, a link (unix mode in the external attributes) or a duplicate name is refused. The writer is deterministic (sorted entries, stored, the time 1980-01-01, unix creator, mode 0644), so the same edits give the same bytes; the reader accepts any order.

`<path>` is relative to the **content root of the app** and uses `/`: its first name is `config` or `assets` and at least one more follows (`config/SceneConfig.xml`, `assets/sprites/a.png`; the overlay folder of the engine's content layer, `FileSystem/CLAUDE.md` "Content overlay", is exactly this shape). It is the rule of `IsConfinedVirtualPath` plus what a Windows checkout adds: no empty, `.` or `..` name, no NUL, no control character, no `\`, no `:`, no name of dots and spaces or ending in one (Windows drops it, so `a.` would be the file `a`). Two paths equal when case is folded are refused, and so is a path that is a folder of another: a checkout on a case-insensitive disk would merge the first and cannot hold the second.

`manifest.json` (UTF-8, at most 4 MiB, a duplicate key and `NaN` refused, every key typed; an unknown key is refused so that a later extension changes `format` instead of being dropped by an old reader):

| Key | |
|-----|---|
| `format` | `1` |
| `game` | `[A-Za-z0-9_]+`, the `game` of the page's `manifest.json` (`tools/web/package.py`); the tool refuses a zip of another app |
| `page` | optional text for the report (where the edits were made), at most 1000 characters, no control character: it is printed |
| `commits` | optional `{"engine": sha, "game": sha}`, each 7 to 64 lower-case hex digits, those of the build the edits were made on (the page's `manifest.json` when the layer was started, kept in the page's record; the page's own when it has none); the app commit is the base |
| `contentVersion` | the `kContentVersion` (an integer) of the build the edits were made on (kept in the page's record; the page's own when it has none) |
| `files` | `{path: {"size": n, "sha256": hex}}` |
| `deleted` | list of paths; none of them is in `files` |

Limits (module constants of `edits_package.py`): 5000 files, 64 MiB a file, 256 MiB together. They are checked from the declared sizes (the manifest's and the zip's, which must agree) before any entry is read, and again while it is read: an entry is read at most as far as the manifest says, so a header that lies about its size is stopped by the read, not by the header. The zip is input nobody trusts: nothing is written by anyone until `read_package` has returned.

`write_package` runs the reader's checks on the manifest it makes, so it never produces what `read_package` refuses.

## Apply: the rules

The page's edits are made on a build of some commit of the app (`commits.game`), and the checkout has moved since. So the tool tells three states of a path apart: the **package** (the page's new file), the **base** (the file at `commits.game`, what the page started from) and the **checkout** (the file now, committed or not). `plan_changes` gives each path one verdict and writes nothing:

| Verdict | When |
|---------|------|
| `unchanged` | the checkout's file equals the package's, whatever the base |
| `update` | the checkout's file equals the base: only the page changed it |
| `new` | no such file in the checkout and none in the base |
| `delete` / `gone` | a deleted path: the file equals the base / is already missing |
| `conflict` | anything else: changed on both sides, deleted in the checkout but changed by the package, a folder or a file in the way, a path that leaves the content root through a link, or **no base** |

- **Nothing is overwritten silently.** `apply_plan` writes nothing at all when the plan has one conflict (a half-applied zip is harder to clean than a refused one); every target is checked against the content root's real path before the first write. Each file goes through a temporary file renamed over the target, so a file is whole or absent, and a run that stops midway is repeated: what it wrote is `unchanged` the second time.
- **Bytes are compared**, not times or git's idea of a change: an uncommitted edit counts as the checkout's change. The package holds no base hash (the page hashes nothing it ships), so the base is read with `git cat-file --filters <commit>:<path from the repository top>`, which gives the file as a checkout would write it (line endings and filters of the repository). No `commits.game`, a commit the checkout does not know, no git or git that cannot run is a warning, and every existing file that differs from the package is a conflict, never a guess; `new`, `unchanged` and `gone` need no base. Git is run as `git -C <content root>` with a list of arguments (`run_git`, the one runner a test replaces), never a shell, with `GIT_DIR` and the like removed from the environment.
- **Warnings** (the plan lists them, no refusal): the checkout's `HEAD` is N commits past `commits.game` (or the commit is not its ancestor), the engine commit of the page is not the engine checkout's `HEAD`.
- **Where the files go.** `find_app` takes the content root from the CMake file that calls `be_add_app_executable(<app>` (comments, `build*`, `.git`, `external`, `node_modules`, `.venv`, `dist` and an `engine/` that has a `.git` are not searched, so the engine itself and an app carrying it both work): the folder of its `CMakeLists.txt`, with `APP_ROOT` left out or `${CMAKE_CURRENT_SOURCE_DIR}`. Any other `APP_ROOT`, a `.cmake` file or an app defined twice needs `--content-root`, which overrides the folder. An edit of an engine default made on a page therefore becomes a file of the app that overrides it (the layer rule of `FileSystem/CLAUDE.md`), never an edit of `engine/`.

## The command

```
python3 tools/webedit/apply_edits.py <zip> [--root <checkout>] [--content-root <dir>] [--as-app <Name>] [--dry-run] [--diff]
```

`--root` is the checkout (default: the current folder; in an app, the app's root, which holds `engine/`). `--as-app <Name>` looks up `<Name>` in the checkout in place of the package's `game`, for a prototype made on the page of one app and carried into an app of its own name (`.claude/skills/script-port/SKILL.md`); the page's app commit is unknown there, so a file the checkout already has and the package changes is a conflict. The report: a line with the app (and the name it is applied as) and the `page`, the warnings, a line when the page is older than the engine, the notes of the migration, a line per file (`new`, `update`, `unchanged`, `delete`, `gone`, `conflict` with its reason), one summary line; `--diff` adds the unified diff of every `update`; `--dry-run` prints the same and writes nothing. Applying the same zip twice changes nothing the second time.

| Exit | |
|------|---|
| 0 | applied, or a dry run with no conflict |
| 1 | refused, nothing written: a conflict, or a page whose `contentVersion` is newer than the engine's `kContentVersion` (update the engine of the checkout first) |
| 2 | wrong package, app not in the checkout, `migrate.py` failed, a wrong argument (`tools/migrate/migrate.py`'s convention) |

**Migration.** A page built from an older engine writes files in the format of that engine. The `*.xml` files of the package are copied into a temporary folder that keeps their paths, `tools/migrate/migrate.py --root <that folder>` of the engine this tool lives in runs there (`sys.executable`; it needs `BagiMigrate` built or a configured build folder, `tools/migrate/CLAUDE.md`), and the migrated bytes are what the plan compares and writes: the checkout gets the current format and the stamp, and a second run finds them `unchanged`. The base of those paths (the package's and the deleted ones) goes through the same migration, and the checkout may equal either the base as committed or the base migrated: an app that ran `Update engine` after the page's commit holds migrated files, one that did not holds the old ones. A package that does not migrate stops the run; a base that does not is a warning and counts as committed only, which can add conflicts and never an overwrite. It is not run on the checkout, where it would rewrite files the package does not bring. migrate.py only treats content files (`config` in the path, root `SceneManager` or `node`), and skips folders it skips everywhere (`build*`, `external`, ...). The engine's number is read from `BECore/Config/ContentVersion.h` with a regular expression on `kContentVersion = <n>;`; no such line is an error, not a guess.

**What stages 2 to 4 write.** The manifest of "The package" and nothing else: `game` from the page's `manifest.json`; `commits` and `contentVersion` are those of the **recorded build** (`<layer>/base.json`, written once C++ reports `kContentVersion`, `web/CLAUDE.md`, "`edits.js`"), the build the edits were made on, because after a newer deploy the page's own are the wrong base (the tool would take the deploy's changes for the edits'); the page's own only when the layer has no record, with a sentence in the message. `base.json` is never a file of the package (the walk visits `config` and `assets` only), `files/<path>` relative to the content root (what the overlay folder holds under its mount name). The page writes no base hash and no migrated file: the base is the app commit, the migration is the tool's. The writer is `web/edits_package.js`, byte for byte `write_package`'s (a test holds the two), with its own synchronous SHA-256 and CRC-32 because `crypto.subtle` is asynchronous and missing on a page opened over plain http. **`deleted` stays empty:** a page cannot delete or rename an asset (`AssetFileOps` refuses it while an overlay is on), because an IDBFS folder cannot hide a file of a lower layer and a removal record would need a whiteout rule in every lookup of `FileSystem`; the format and the tool already take `deleted`, so a later entry fills it with no new `format`.
