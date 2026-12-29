# tools/changelog

The engine's changelog and version, and on request an app's own ("An app's changelog"). Standard library only, Python 3.10+. `changelog.py` is run by the skill `todo-merge` after it merges an engine entry (never by a developer: the fragment of an entry is written from the merged result); the files it owns are `changelog/*.md`, `CHANGELOG.md` and the three macro lines of `src/Modules/BECore/Utils/EngineVersion.h`. Tests: `.venv/bin/python -m pytest tools/changelog/tests` (on a copy of the layout in a temp folder, never on the real files).

```bash
python3 <engine>/tools/changelog/changelog.py current                         # the version of the header
python3 <engine>/tools/changelog/changelog.py propose --draft FILE            # the bump of the draft on the version of the header ("Fragments")
python3 <engine>/tools/changelog/changelog.py key --entry ID                  # the key of the entry's next merge: ID, or ID@<n> ("Fragments")
python3 <engine>/tools/changelog/changelog.py add --draft FILE --bump major|minor|patch|auto [--version X] [--date D] [--content-version N] [--dry-run]
python3 <engine>/tools/changelog/changelog.py render [--check]                # regenerate CHANGELOG.md (--check: only compare)
python3 <engine>/tools/changelog/changelog.py check                           # ctest BagiChangelogCheck
python3 <engine>/tools/changelog/changelog.py breaking --since <commit|version|pointer> [--repo E] [--json] [--all] [--check]
python3 <engine>/tools/changelog/changelog.py renumber --plan|--apply [--floor V] [--ref R ...]
python3 <engine>/tools/changelog/changelog.py install-driver                   # once per clone (below)
python3 <engine>/tools/changelog/changelog.py settle                           # inside a merge in progress (below)
```

Every command takes `--root E` (the engine folder, or an app's; default the engine the tool is in); `breaking` calls it `--repo E` (`engine` in an app) too.

## Fragments

One fragment per merge of an engine entry, `changelog/<key>.md`, a file of its own so that two PC branches that each merge an entry never touch the same lines. It is never edited by hand after the merge; `CHANGELOG.md` is generated from the fragments (newest version first) and `check` holds it to them.

```
# <entry title>

- Version: 0.4.0
- Entry: <id>
- Merge: 2                      (only for a later merge of the entry)
- Date: 2026-11-15
- Bump: major | minor | patch
- Content version: 6            (only when the entry bumped kContentVersion)

## Added            (each section optional: `- ` bullets, indented lines continue a bullet)
## Changed
## Breaking         (only what docs/guide/compatibility.md calls stable, an experimental break is a Changed bullet starting `Experimental:`; every bullet carries `Adapt: <how an app follows>.`)
## Migration        (what an app runs: the migrate command and the step)
```

The **key** is the entry id for its first merge and `<id>@<n>` for its n-th (an entry merged in slices, each slice a change of its own): the file name, and the key `todo.py version next --entry` gives its number under, so the repeat of one merge keeps its number and a later merge gets a new one. `key --entry <id>` prints the next one; a draft of a later merge carries its `Merge` line, so a repeated `add` of a merge already written is refused, never written as the next merge.

A **draft** is the same without the `Version` and `Date` lines (`add` fills them and refuses a draft that has them). The numbers are `MAJOR.MINOR.PATCH`, a bump resets the parts below its own, and what a draft needs depends on the version:

| Version | Non-empty `Breaking` | Else, non-empty `Added` | Else |
|---|---|---|---|
| below 1.0.0 | `minor` | `patch` | `patch` |
| from 1.0.0 | `major` | `minor` | `patch` |

`propose` and `--bump auto` give the cell, by the header's version. Only `Breaking` is forced (a smaller bump is refused); the `minor` of `Added` is a proposal and `patch` stays accepted. Below 1.0.0 `major` is only the release of 1.0.0, never proposed.

## What a version means

The number comes from the store's counter (`tools/todo/CLAUDE.md`, "Commands"), shared by every PC branch: `todo-merge` takes it with `todo.py version next` and passes it as `add --version X`. A version therefore says **this tree holds the change numbered N**, not that it holds everything up to N: the numbers in between may belong to another branch, so gaps are normal. `breaking --since <version>` still lists the fragments of this tree by number. Without `--version`, `add` computes the header plus the bump; that is for the tool's tests and a repository without a store.

## Releasing a major version

After 1.0.0 a new MAJOR comes with a breaking entry through `todo-merge`. `propose` reads the header of its own tree while `add` judges by the number it is given, so a PC branch not synchronised since 1.0.0 still proposes by the 0.x rule and the dry run with the counter's forecast refuses it: synchronise first.

Before the counter moves to any new MAJOR, 1.0.0 included: `python3 CI/scripts/check_deprecated.py --root . --fail` lists the deprecated names the last release already had, which this release removes. A forwarding header or a Python alias that only a comment marks is not seen: look for those by hand.

1.0.0 itself is a release fragment, not the merge of an entry, made with the PC branches synchronised:

1. a draft titled `Release 1.0.0` with `- Entry: engine-1-0-0` and a `Changed` bullet;
2. the owner moves the counter: `todo.py version set 1.0.0 --expected <value of version get>`;
3. `changelog.py add --draft FILE --bump major --version 1.0.0`;
4. one commit `Release 1.0.0` of `changelog/`, `CHANGELOG.md` and the header;
5. `/sync` moves `main` and tags `v1.0.0`.

## What `add` refuses (exit 1, nothing written)

A `--version` that is not above every fragment of the tree (the bump is not compared with it, save for the next two); a bump smaller than a Breaking section forces (`patch` for a number below 1.0.0, `minor` or `patch` from it); `Bump: major` with a number that is not `X.0.0` (X >= 1), or such a number with another bump (a mistyped release); a Breaking bullet without `Adapt:`; a key that already has a fragment, or a `Merge` that is not the entry's next (`key`); a draft without `Content version` while `kContentVersion` (`Config/ContentVersion.h`) is higher than every `Content version` of the fragments (the entry bumped it and forgot its Migration section); a `Content version` above `kContentVersion` or not above the log's; a broken log, or a header whose version is not the highest fragment's.

The two refusals of a bump go by the number the fragment gets, not by the header, so `check` holds every fragment to its own `Version` and the 0.x history stays valid after 1.0.0.

The first fragment of an empty log (`baseline.md`) takes the header's version as it is: it records where the log starts and moves nothing. Then `add` writes the fragment, rewrites the three `#define BE_ENGINE_VERSION_*` lines (nothing else of the header, line endings kept) and regenerates `CHANGELOG.md`. `--dry-run` runs every refusal and prints what it would write. `--content-version N` stands for `kContentVersion` in the comparison: `todo-merge` dry-runs on the base, before the merge, where the header still holds the old number while the draft describes the branch, so it passes the branch's value; the real `add` after the merge never passes it. `--date` must be a calendar date.

## What `check` reports (exit 1, one line per problem naming the file)

Ctest `BagiChangelogCheck` (`tests/CMakeLists.txt`) and `tests/test_real_tree.py` run it on the real tree. It reports: a malformed fragment; a bump its `Version` refuses; a Breaking bullet without `Adapt:`; a fragment not named after its key; a repeated version; the highest fragment version differing from the header; `CHANGELOG.md` missing or differing from the rendering. Gaps between versions are allowed. It does **not** compare `kContentVersion` with the fragments: a branch that bumped it has no fragment until `todo-merge` adds one after the merge, and the ctest would fail the branch.

## Merging: the two generated files never conflict

`EngineVersion.h` (the highest fragment's version) and `CHANGELOG.md` (the rendering) follow from the fragments, which never conflict, yet a merge where both sides added a fragment changes the same lines of both. Two parts take it off every merge (`sync`, `todo-merge`; any other merge in a clone with the config gets the driver):

- **The git merge driver** `bagi-changelog` (`.gitattributes` names exactly those two paths; `install-driver` registers `python3 tools/changelog/changelog.py merge-driver %O %A %B %P` in the clone's local config (the interpreter by name: an absolute path breaks on a Python upgrade; on Windows the first of `python3`, `py -3`, `python` that runs), which its worktrees share, so once per clone; `pc_sync.py status` reports `changelog_driver`). For the header it sets all three sides to the highest version and line-merges the rest with `git merge-file`, so a conflict is left only where the sides edit the same other line. For the log it takes the union of the version blocks of both sides minus a block one side removed (the fragments of the other side are not in the working tree yet, so it cannot render). The driver runs `tools/changelog/changelog.py` of the checkout that merges: a checkout without it, or a clone without the config (git then merges those two files as text), leaves the files conflicted, which `settle` also takes.
- **`settle`**, run in the checkout during a merge that has not been committed (`merge --no-commit`): exit 1, touching nothing, outside a merge (no `MERGE_HEAD`) or when any conflicted path is not one of the two. Otherwise it rebuilds a conflicted header from the stages with the same rule as the driver, sets the header to the highest fragment version, renders `CHANGELOG.md`, runs `check` and stages both; exit 1 on a problem of `check` (a version two fragments share, a malformed fragment), after which the caller aborts the merge. It makes the result exact whatever the driver left, so it runs after every such merge, conflicted or not.

## `breaking`: what an engine update breaks for an app

Read-only (`rev-parse`, `log`, `show-superproject-working-tree`; it never fetches, so the repository must already hold the commits). Lists the fragments added after a point, newest version first, with the Breaking bullets (their `Adapt:` text) and the Migration lines; by default only the entries that have one of the two, `--all` lists every entry. The point:

- a **commit** (or any name git resolves): the fragment files `git log --diff-filter=A` shows added in `<commit>..HEAD`, so the commits of a `--no-ff` merged branch count;
- a **version** `0.3.0`: the fragments with a higher version, no git;
- `pointer`: the commit the superproject of `E` records for it (`HEAD:<path>` there); not a submodule is an error. An app runs it before taking an engine merge.

A point older than the first fragment adds one line: the log starts at that version and `git log <point>..HEAD` has the rest. `--json` has `since`, `kind`, `commit`, `log_starts`, `before_the_log`, `breaking` (any listed entry has a Breaking section) and `entries` (the fields of a fragment, bullets as lists). `--check` exits 1 when `breaking` is true (an app's CI); without it the exit is 0 whatever is listed.

## `renumber`: the one-off move to the shared counter

Before the counter, `main` and each `games/*` numbered entries on their own, so one number could mean different entries. `renumber` gives every fragment above `--floor` one sequence over `main` and every local `games/*`, ordered by `Date`, then by when the fragment first appeared in git, then by id; each keeps its `Bump`. The order never reads the numbers being replaced, so the plan stays the same while the branches are renumbered one by one.

`--plan` prints the new numbers and `highest:`, and writes nothing. `--apply` rewrites this tree only: the `Version` line of its fragments, the header and `CHANGELOG.md`; it commits nothing and refuses a fragment above the floor that no read branch holds. This is the one sanctioned edit of a merged fragment.

The steps are the owner's, on one PC, with the other PCs pushed first: on `main` and each `games/*` run `--apply` and commit `Changelog: renumber after the shared counter`; then raise the counter to `highest:` when that is above its value (`todo.py version set <highest> --expected <value>`). Do it before the next `todo-merge` of an engine entry: until then `add --version` refuses a number that is not above the tree's fragments.

Exit codes: 0 ok, 1 a refusal of `add`, a failed `check` or `render --check`, or `breaking --check` with a Breaking entry; 2 a file or a point the command needs is not there (no version header, no draft, an unknown commit, not a submodule), for every command including `add` and `check`, and also input that `propose` or `breaking` cannot read (a malformed draft or log).

## An app's changelog

An app turns its changelog on with one file, `<app root>/changelog/version.txt`, one line `x.y.z`. The root picks the layout: with `src/Modules/BECore/Utils/EngineVersion.h` it is the engine, else with that file an app, else an error. The fragments lie beside the file and `CHANGELOG.md` is at the app's root. The bump rules, sections, keys and refusals are the engine's, except:

- the version is read from and written to `version.txt`;
- there is no content version: `add` and `check` refuse a `Content version` line;
- `CHANGELOG.md` is for the app's users: no note about the generator and no `Entry` and `Bump` line;
- `renumber` is refused.

The commands run from the app's root with `--root .` (the default is the engine):

```bash
python3 engine/tools/changelog/changelog.py check --root .
```

The number comes from a counter of the app's own in the store, `<area>-version`, so two PC branches never give one number twice: `todo.py version next --counter <area>-version --bump <b> --entry <key>`, passed to `add --version`. The owner makes the counter once, equal to the first `version.txt`: `todo.py version set <v> --counter <area>-version --expected none`. A new MAJOR is also `version set`.

Turning it on:

1. write `changelog/version.txt`;
2. add a baseline draft (`- Entry: baseline`, one `Added` bullet) with `add --draft FILE --bump patch --root .`;
3. add to `.gitattributes` the lines `/changelog/version.txt merge=bagi-changelog text eol=lf` and `/CHANGELOG.md merge=bagi-changelog text eol=lf`;
4. run `install-driver --root .` once per clone.

The driver takes the higher of the two versions; `settle --root .` does for an app what it does for the engine.

The desktop packages (the editor's and the app's own macOS app, the Windows folder, a desktop package) carry `version.txt` and `CHANGELOG.md` in `content/app/`, under the names they have here; a web page and an APK carry neither. Which version a package shows: `tools/export/CLAUDE.md`.

### What a merge writes

What `todo-merge` does for an entry of an app, as section `Changelog and version` of the app's rules file. It is on when that section names the area and `changelog/version.txt` exists on `<base>`. `<changelog>` is `python3 engine/tools/changelog/changelog.py`, run in the app's root with `--root .`.

- **Generated files (dry check).** A conflict in exactly `changelog/version.txt` and `CHANGELOG.md` is no conflict: `<changelog> install-driver --root .` and the dry run again.
- **Draft.** For the app's users: plain words, no file names, English unless the app's rules say else. `Entry` and `Merge` as for the engine ("Fragments"), no `Content version`. An entry that no user notices (a refactor, tests, developer docs, the build) gets no draft: the report says why, and the bump question offers `No fragment`, then the proposed answer. With it no number is taken and nothing is committed.
- **Forecast.** `propose`, then `add --draft <file> --bump <b> --version <forecast> --dry-run`, the forecast counted from `todo.py version get --counter <area>-version`. With no counter yet there is no forecast (dry-run without `--version`), and the report gives the owner's `version set` line.
- **Merge.** When the base moved: merge with `--no-commit`, `<changelog> settle --root .`, `git commit --no-edit --cleanup=strip`; a failing `settle`: `git merge --abort`.
- **Commit**, after the yes: `todo.py version next --counter <area>-version --bump <b> --entry <key>`, `add --draft <file> --bump <b> --version <number>`, `git add changelog CHANGELOG.md`, one commit `Changelog: <title> (<version>)`. A failed `next` stops this step only; no number is made up.

The paragraph an app copies into section `Changelog and version` of its rules file, with its area for `<area>`:

```
On for an entry of the area `<area>` when `changelog/version.txt` exists on `<base>`: `todo-merge` does what
`engine/tools/changelog/CLAUDE.md`, "An app's changelog", "What a merge writes" says, the counter `<area>-version`.
```
