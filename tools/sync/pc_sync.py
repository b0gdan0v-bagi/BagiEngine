#!/usr/bin/env python3
"""The git side of the skill `/sync`: a PC's branch `<user>/<pc>`, `main` and the engine's game branches, one repository per run.

Each repository syncs itself. The engine's `main` is a showcase of releases, each tagged `v<X.Y.Z>`; the engine work a game
needs lives on a game branch of the engine, `<area>/<user>/<pc>` (`mahjong/bogdanov/macpro`), and reaches `main` only by the
owner's merge of the game branches (the skill's `/sync merge-games`). Run from the engine's main checkout this helper works the
engine's PC branch and `main` and lists the game branches on origin with the files two of them change. Run from a game's root
it works that game and its `engine/`, which stands on the game's branch: a game's `main` is a showcase whose pointer always
names a commit on a branch of the engine's origin, so any PC that takes it finds its engine. The skill merges; this helper
reads the state and makes only the moves that cannot lose work:

    pc_sync.py status   [--json]   the repository: its branch, clean or not, what origin's main has that the PC branch has not
                                   and back; the engine's version tag and game branches, or a game's engine/ on its branch
    pc_sync.py fetch    [--json]   `git fetch origin` in the repository (and its tags), and in a game's engine/ (read only)
    pc_sync.py follow   [--json]   a game: its engine/ -> the commit the game records (fast-forward only); in a merge whose only
                                   conflict is the pointer, the newer side when one holds the other, staged
    pc_sync.py take     [--json] [--tag vX.Y.Z]
                                   a game: its engine/ -> the tag (the newest by default) when that is a fast-forward; one
                                   that is not is left to the skill's merge
    pc_sync.py advance  [--json]   local main -> the PC branch (fast-forward only, and only when it holds origin's main); the
                                   engine's main then gets the tag of its version when it has none; a game's only when the
                                   engine commit it records is on the engine's origin
    pc_sync.py adopt    [--json]   the move of this PC: the PC branch from main (an existing one is taken when one of the two
                                   holds the other); from a game its engine/ onto the game branch, at the commit it stands on
    pc_sync.py pushes   [--json]   one `git -C <repo> push origin <ref>` line per branch or tag that origin lacks, in the order
                                   to push them (a game's engine/ branch first); `--repo` repeats for several checkouts, and
                                   with --json every ref is an entry with its state (`ahead`, `new`, `ok`, `behind`, `diverged`,
                                   `skip`): what the owner's push tab of the Mac app shows (BagiApp, `app-mac-push-tab`)

The PC name: the environment's BAGI_USER and BAGI_PC, else `git config --global bagi.user` and `bagi.pc`, else the `.env` of the
checkout (the rule of the BagiTodo CLI, so the loop and this helper agree). Nothing is pushed, pulled, reset or forced here.
Standard library only. Exit codes: 0 done, 2 refused (the row's problem), 1 an error.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

MAIN = "main"
REMOTE = "origin"
KIT = "engine"  # the engine's name in rows, and the path of its submodule in a game
CONFIG_CHANGELOG_DRIVER = "merge.bagi-changelog.driver"  # set by `changelog.py install-driver`
VERSION_HEADER = "src/Modules/BECore/Utils/EngineVersion.h"
TAG_RE = re.compile(r"v(\d+)\.(\d+)\.(\d+)")
ORIGIN_TAGS = "refs/pc-sync/origin-tags/"  # the tags of origin as the last fetch saw them: what `pushes` needs not name
NOT_GAME_BRANCHES = ("todo", "feature", "games")  # first segments of three-part branch names that are no game branch
AREA_ROW_RE = re.compile(r"^\|\s*(?:app|game)\s*\|\s*`([a-z0-9][a-z0-9-]*)`", re.MULTILINE)
AREA_FILE = ".claude/rules/todo-project.md"
PUSH_GUARD = "no-push"  # the old rule "never push from engine/" set `remote.origin.pushurl` to a value starting with this
PC_VARS = ("BAGI_USER", "BAGI_PC")
PC_GIT_KEYS = ("bagi.user", "bagi.pc")
PC_NAME_RE = re.compile(r"[a-z0-9][a-z0-9-]*")
EXIT_OK, EXIT_ERROR, EXIT_REFUSED = 0, 1, 2


class SyncError(RuntimeError):
    pass


def git(repo: Path, *args: str, check: bool = True) -> str:
    done = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True, encoding="utf-8")
    if check and done.returncode != 0:
        raise SyncError(f"git -C {repo} {' '.join(args)}: {done.stderr.strip() or done.stdout.strip()}")
    return done.stdout.strip() if done.returncode == 0 else ""


def rev(repo: Path, ref: str) -> str:
    return git(repo, "rev-parse", "-q", "--verify", f"{ref}^{{commit}}", check=False)


def is_ancestor(repo: Path, old: str, new: str) -> bool:
    return subprocess.run(["git", "-C", str(repo), "merge-base", "--is-ancestor", old, new], capture_output=True).returncode == 0


def count(repo: Path, old: str, new: str) -> int:
    return int(git(repo, "rev-list", "--count", f"{old}..{new}"))


def on(repo: Path) -> str:
    return git(repo, "symbolic-ref", "--short", "-q", "HEAD", check=False)


def carries_engine(repo: Path) -> bool:
    """Whether the repository's .gitmodules has a submodule at the path `engine`: what makes a folder a game."""
    modules = repo / ".gitmodules"
    if not modules.is_file():
        return False
    listed = git(repo, "config", "-f", str(modules), "--get-regexp", r"^submodule\..*\.path$", check=False)
    return any(line.split(" ", 1)[-1].strip() == KIT for line in listed.splitlines())


def changes(repo: Path) -> list[str]:
    """Uncommitted changes, without a game's engine pointer: a moved pointer is the sync's own work in progress."""
    # not through git(): its strip() would eat the leading space of the first line and shift its path
    out = subprocess.run(["git", "-C", str(repo), "status", "--porcelain"], capture_output=True, text=True, encoding="utf-8", check=True).stdout
    lines = [line for line in out.splitlines() if line.strip()]
    return [line for line in lines if not (line[3:] == KIT and carries_engine(repo))]


def read_env_file(path: Path) -> dict[str, str]:
    values: dict[str, str] = {}
    if not path.is_file():
        return values
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, _, value = line.removeprefix("export ").partition("=")
        values[key.strip()] = value.strip().strip("'\"")
    return values


def pc_branch(checkout: Path) -> str:
    """`<user>/<pc>`, by the rule of BagiTodo's `layout.pc_setting`: one name alone, a name that is no plain lower-case word,
    or a git config and a `.env` that disagree are refused, so no branch is cut from a base nobody made."""
    listed = git(checkout, "config", "--global", "--includes", "--get-regexp", r"^bagi\.(user|pc)$", check=False)
    machine = {key: value.strip() for key, _, value in (line.partition(" ") for line in listed.splitlines())}
    env_file = checkout / ".env"
    local = read_env_file(env_file)
    names = []
    for var, key in zip(PC_VARS, PC_GIT_KEYS):
        value = os.environ.get(var, "").strip()
        if not value:
            from_git, from_file = machine.get(key, ""), local.get(var, "").strip()
            if from_git and from_file and from_git != from_file:
                raise SyncError(f"git config --global {key} is {from_git!r}, {var} in {env_file} is {from_file!r}: correct one of the two")
            value = from_git or from_file
        names.append(value)
    if not any(names):
        commands = " and ".join(f"git config --global {key} <name>" for key in PC_GIT_KEYS)
        raise SyncError(f"no PC name: {commands} (or {' and '.join(PC_VARS)} in {env_file})")
    for var, value in zip(PC_VARS, names):
        if not PC_NAME_RE.fullmatch(value):
            raise SyncError(f"{var} is {value!r}: both names are set, as lower-case words (bogdanov, macpro), or neither")
    return "/".join(names)


def game_area(game: Path) -> str:
    """The game's todo area: the `app` or `game` row of its `.claude/rules/todo-project.md`, which also names its engine branch."""
    path = game / AREA_FILE
    match = AREA_ROW_RE.search(path.read_text(encoding="utf-8")) if path.is_file() else None
    if not match:
        raise SyncError(f"{path} has no row `| app | `<area>` |`: the area names the engine branch <area>/<user>/<pc>")
    return match.group(1)


class Layout:
    """The repository one run works: the engine, or one game with its engine/ on the game branch."""

    def __init__(self, start: Path, pc: str | None = None):
        top = git(start, "rev-parse", "--show-toplevel", check=False)
        if not top:
            raise SyncError(f"{start} is not in a git repository")
        self.root = Path(top).resolve()
        if git(self.root, "rev-parse", "--show-superproject-working-tree", check=False):
            raise SyncError(f"{self.root} is a submodule: run from the engine's own checkout or from a game's root")
        git_dir = git(self.root, "rev-parse", "--path-format=absolute", "--git-dir")
        common = git(self.root, "rev-parse", "--path-format=absolute", "--git-common-dir")
        if Path(git_dir).resolve() != Path(common).resolve():
            raise SyncError(f"{self.root} is a linked worktree (a worker folder): run from the main checkout")
        self.game_mode = carries_engine(self.root)
        self.name = self.root.name if self.game_mode else KIT
        self.area = game_area(self.root) if self.game_mode else ""

    def kit_branch(self, pc: str) -> str:
        """A game's engine/ branch: `<area>/<user>/<pc>`."""
        return f"{self.area}/{pc}"


# --- versions and tags of the engine -------------------------------------------------------------------------------------------


def version_at(repo: Path, commit: str) -> str:
    """`X.Y.Z` of the engine's version header in a commit, or "" without one."""
    text = git(repo, "show", f"{commit}:{VERSION_HEADER}", check=False)
    numbers = [re.search(rf"^#define BE_ENGINE_VERSION_{name}[ \t]+(\d+)[ \t]*$", text, re.MULTILINE) for name in ("MAJOR", "MINOR", "PATCH")]
    return ".".join(match.group(1) for match in numbers) if all(numbers) else ""


def version_commit(repo: Path, branch: str, version: str) -> str:
    """The commit of the branch's first-parent line where the header became `version`: the oldest of the newest run of commits
    that touch the header and carry it (a later edit of the header's comments keeps the tag on the bump)."""
    found = ""
    for commit in git(repo, "log", "--first-parent", "--format=%H", "-n", "200", branch, "--", VERSION_HEADER).splitlines():
        if version_at(repo, commit) != version:
            break
        found = commit
    return found or rev(repo, branch)


def tags(repo: Path) -> list[str]:
    """The version tags, newest first."""
    names = [name for name in git(repo, "tag", "-l", "v*").splitlines() if TAG_RE.fullmatch(name)]
    return sorted(names, key=lambda name: tuple(int(part) for part in TAG_RE.fullmatch(name).groups()), reverse=True)


def tag_main(repo: Path) -> str:
    """The tag `v<X.Y.Z>` of main's version, made (annotated) when it does not exist yet; "" when main carries no version."""
    version = version_at(repo, MAIN)
    if not version:
        return ""
    name = f"v{version}"
    if not rev(repo, f"refs/tags/{name}"):
        git(repo, "tag", "-a", name, "-m", name, version_commit(repo, MAIN, version))
    return name


# --- rows ------------------------------------------------------------------------------------------------------------------------


def on_origin(sub: Path, commit: str) -> bool:
    """Whether a branch of the engine's origin, as the last fetch saw it, holds the commit: what makes a pointer fit for a
    game's main (another PC fetches it with the branch)."""
    if not (commit and (sub / ".git").exists() and rev(sub, commit)):
        return False
    return bool(git(sub, "for-each-ref", "--contains", commit, "--format=%(refname)", f"refs/remotes/{REMOTE}/", check=False))


def recorded(game: Path, ref: str) -> str:
    """The engine commit a commit of the game records (its gitlink at `engine`)."""
    entry = git(game, "ls-tree", ref, KIT, check=False).split()
    return entry[2] if len(entry) > 2 else ""


def game_branches(engine: Path) -> list[dict]:
    """The game branches on origin (`<area>/<user>/<pc>`) against the engine's main: what each holds and the files it changes."""
    base = rev(engine, f"refs/heads/{MAIN}") or rev(engine, f"refs/remotes/{REMOTE}/{MAIN}")
    prefix = f"refs/remotes/{REMOTE}/"
    rows = []
    for ref in git(engine, "for-each-ref", "--format=%(refname)", prefix).splitlines():
        name = ref.removeprefix(prefix)
        parts = name.split("/")
        if len(parts) != 3 or parts[0] in NOT_GAME_BRANCHES or not all(PC_NAME_RE.fullmatch(part) for part in parts):
            continue
        row: dict = {"branch": name, "head": rev(engine, ref), "ahead": count(engine, base, ref) if base else 0}
        row["behind"] = count(engine, ref, base) if base else 0
        row["files"] = git(engine, "diff", "--name-only", f"{base}...{ref}").splitlines() if base and row["ahead"] else []
        row["titles"] = git(engine, "log", "--format=%s", "--no-merges", "-n", "20", f"{base}..{ref}").splitlines() if base else []
        rows.append(row)
    return rows


def overlaps(branches: list[dict]) -> dict[str, list[str]]:
    """The files two or more game branches change against main: what the owner keeps apart, seen before the merge."""
    touched: dict[str, list[str]] = {}
    for row in branches:
        for path in row["files"]:
            touched.setdefault(path, []).append(row["branch"])
    return {path: names for path, names in sorted(touched.items()) if len(names) > 1}


def repo_row(layout: Layout, pc: str) -> dict:
    """The repository, read without changing anything; a game's row also reads its engine/ on the game branch."""
    name, path = layout.name, layout.root
    row: dict = {"repo": name, "path": str(path), "main": MAIN, "pc": pc, "on": on(path), "problem": ""}
    row["dirty"] = changes(path)
    row["pc_head"] = rev(path, f"refs/heads/{pc}")
    row["main_head"] = rev(path, f"refs/heads/{MAIN}")
    row["origin_main"] = rev(path, f"refs/remotes/{REMOTE}/{MAIN}")
    row["origin_pc"] = rev(path, f"refs/remotes/{REMOTE}/{pc}")
    if not layout.game_mode:
        row["changelog_driver"] = bool(git(path, "config", "--local", "--get", CONFIG_CHANGELOG_DRIVER, check=False))
        if row["main_head"]:
            row["version"] = version_at(path, MAIN)
            row["tagged"] = bool(row["version"] and rev(path, f"refs/tags/v{row['version']}"))
        row["game_branches"] = game_branches(path)
        row["overlaps"] = overlaps([branch for branch in row["game_branches"] if branch["ahead"]])
    else:
        row["area"] = layout.area
        row["kit"] = submodule_row(path, layout.kit_branch(pc))
    if not row["pc_head"]:
        row["problem"] = f"no branch {pc}: run adopt"
        return row
    if layout.game_mode:
        row["pointer_on_origin"] = on_origin(path / KIT, recorded(path, row["pc_head"]))
    kit = row.get("kit") or {}
    if row["on"] != pc:
        row["problem"] = f"on {row['on'] or 'a detached commit'}, not on {pc}"
    elif row["dirty"]:
        row["problem"] = f"uncommitted changes: {', '.join(line[3:] for line in row['dirty'][:5])}"
    elif kit.get("problem"):
        row["problem"] = kit["problem"]
    elif kit.get("pointer_moved"):
        row["problem"] = (f"{KIT}/ stands on {kit['head'][:8]}, the game records {kit['pointer'][:8]}: commit the pointer "
                          f"(git add {KIT}) or run follow")
    if row["origin_main"]:
        row["to_take"] = count(path, row["pc_head"], row["origin_main"])  # what the PC branch lacks of origin's main
    if row["main_head"]:
        row["to_give"] = count(path, row["main_head"], row["pc_head"])  # what main will get from the PC branch
        row["main_behind_pc"] = is_ancestor(path, row["main_head"], row["pc_head"])
    if row["origin_pc"] and not is_ancestor(path, row["origin_pc"], row["pc_head"]):
        row["problem"] = row["problem"] or f"{REMOTE}/{pc} has commits {pc} lacks: another clone pushed it, merge by hand"
    return row


def submodule_row(game: Path, branch: str) -> dict:
    """A game's engine/ against its game branch `branch`: on it and clean, the pointer, whether origin has its commit
    (`on_origin`), what of the branch is not pushed (`unpushed`) and the newest version tag (`tag`, `has_tag`, `behind_tag`)."""
    sub = game / KIT
    row: dict = {"game": game.name, "path": KIT, "branch": branch, "problem": ""}
    if not (sub / ".git").exists():
        return row | {"problem": f"{game.name}/{KIT} is not checked out"}
    row["on"] = on(sub)
    row["head"] = rev(sub, "HEAD")
    row["dirty"] = bool(git(sub, "status", "--porcelain"))
    row["pointer"] = recorded(game, "HEAD")
    row["pointer_moved"] = row["pointer"] != row["head"]
    row["on_origin"] = on_origin(sub, row["head"])
    remote = rev(sub, f"refs/remotes/{REMOTE}/{branch}")
    row["unpushed"] = count(sub, remote, row["head"]) if remote else None  # None: origin has no such branch yet
    found = tags(sub)
    if found:
        row["tag"] = found[0]
        row["has_tag"] = is_ancestor(sub, rev(sub, found[0]), row["head"])
        row["behind_tag"] = count(sub, row["head"], found[0])
    if row["on"] != branch:
        row["problem"] = f"{KIT}/ is on {row['on'] or 'a detached commit'}, not on {branch}: run adopt"
    elif row["dirty"]:
        row["problem"] = f"{KIT}/ has uncommitted changes"
    elif remote and not is_ancestor(sub, remote, row["head"]):
        row["problem"] = f"{REMOTE}/{branch} has commits {KIT}/ lacks: another clone pushed it, merge by hand"
    return row


def status(layout: Layout, pc: str) -> dict:
    return {"rows": [repo_row(layout, pc)]}


def fetch(layout: Layout, pc: str) -> dict:
    path = layout.root
    if not git(path, "remote", "get-url", REMOTE, check=False):
        return {"rows": [{"repo": layout.name, "problem": f"no remote {REMOTE}"}]}
    runs = [[path, "--prune"]]
    if layout.game_mode and (path / KIT / ".git").exists():
        runs.append([path / KIT, "--prune", "--tags"])  # the engine's origin: its branches hold the pointers, its tags /sync engine
    else:
        runs.append([path, "--no-tags", f"+refs/tags/*:{ORIGIN_TAGS}*"])  # which tags origin has, for `pushes`
    for folder, *flags in runs:
        done = subprocess.run(["git", "-C", str(folder), "fetch", REMOTE, *flags], capture_output=True, text=True, encoding="utf-8")
        if done.returncode != 0:
            return {"rows": [{"repo": layout.name, "problem": f"fetch of {folder.name} failed: {done.stderr.strip()}"}]}
    report = status(layout, pc)
    report["rows"][0]["fetched"] = True
    return report


def follow(layout: Layout, pc: str) -> dict:
    """The game's engine/ to the commit the game records, after its merge of origin's main (git moves the gitlink, not the
    submodule's checkout). In a merge whose pointer conflicts, the newer side when one holds the other is staged: both sides
    are commits of the engine, so the newer holds the older's work. Only fast-forwards of the game branch: engine/ with work
    the recorded commit lacks, or two commits apart, is refused (the engine branches are merged by hand)."""
    game, sub = layout.root, layout.root / KIT
    row: dict = {"repo": layout.name, "pc": pc, "problem": "", "done": False}
    kit = submodule_row(game, layout.kit_branch(pc))
    sides = {int(entry.split()[2]): entry.split()[1] for entry in git(game, "ls-files", "-u", "--", KIT).splitlines()}
    if on(game) != pc:
        row["problem"] = f"on {on(game) or 'a detached commit'}, not on {pc}"
    elif kit["problem"]:
        row["problem"] = kit["problem"]
    if row["problem"]:
        return {"rows": [row | {"kit": kit}]}
    target = ""
    if sides:
        ours, theirs = sides.get(2, ""), sides.get(3, "")
        missing = [side for side in (ours, theirs) if not rev(sub, side)]
        if not ours or not theirs or missing:
            row["problem"] = f"{KIT}/ lacks {', '.join(side[:8] for side in missing) or 'a side'} of the pointer: fetch first"
        elif is_ancestor(sub, ours, theirs):
            target = theirs
        elif is_ancestor(sub, theirs, ours):
            target = ours
        else:
            row["problem"] = (f"both sides moved the pointer apart ({ours[:8]}, {theirs[:8]}): merge --abort, then merge the "
                              f"engine branches in {KIT}/")
        row["conflict"] = True
    else:
        target = git(game, "ls-files", "-s", "--", KIT).split()[1]
    head = kit["head"]
    if not row["problem"]:
        if not rev(sub, target):
            row["problem"] = f"{KIT}/ lacks {target[:8]}: fetch, or the PC that recorded it has not pushed its engine branch"
        elif head != target and is_ancestor(sub, target, head):
            row["problem"] = f"{KIT}/ has commits {target[:8]} lacks: commit the pointer (git add {KIT})"
        elif head != target and not is_ancestor(sub, head, target):
            row["problem"] = (f"{KIT}/ ({head[:8]}) and the recorded {target[:8]} moved apart: merge the engine branches in "
                              f"{KIT}/ by hand")
    if row["problem"]:
        return {"rows": [row | {"kit": kit}]}
    if head != target:
        git(sub, "merge", "--ff-only", "-q", target)
    if sides:
        git(game, "add", KIT)
    kit_after = submodule_row(game, layout.kit_branch(pc))
    return {"rows": [row | {"done": True, "moved": head != target, "was": head, "kit": kit_after}]}


def take(layout: Layout, pc: str, tag: str = "") -> dict:
    """The game's engine/ to a version tag (the newest by default): a fast-forward of the game branch is made here, and only
    then; a branch with work of its own is left for the skill's merge of the tag (`state` "merge"). The game then shows
    `engine` modified: its migration and pointer commit are the skill's."""
    row = repo_row(layout, pc)
    if row["problem"]:
        return {"rows": [row | {"done": False}]}
    sub, kit = layout.root / KIT, row["kit"]
    name = tag or kit.get("tag", "")
    commit = rev(sub, f"refs/tags/{name}") if name else ""
    if not commit:
        row["problem"] = f"{KIT}/ has no tag {name}: fetch first" if name else f"{KIT}/ has no version tag: fetch first"
        return {"rows": [row | {"done": False}]}
    row |= {"tag": name, "version": version_at(sub, commit), "was": kit["head"]}
    if is_ancestor(sub, commit, kit["head"]):
        return {"rows": [row | {"done": True, "moved": False, "state": "has it"}]}
    if not is_ancestor(sub, kit["head"], commit):
        titles = git(sub, "log", "--format=%s", "--no-merges", "-n", "20", f"{commit}..{kit['head']}").splitlines()
        return {"rows": [row | {"done": True, "moved": False, "state": "merge", "titles": titles}]}
    git(sub, "merge", "--ff-only", "-q", commit)
    return {"rows": [repo_row(layout, pc) | {"problem": "", "done": True, "moved": True, "state": "fast-forward", "tag": name,
                                             "version": row["version"], "was": kit["head"]}]}


def advance(layout: Layout, pc: str) -> dict:
    """Local main to the PC branch: only a fast-forward, and only when the PC branch already holds origin's main (else the
    push of main would be refused). The engine's main then gets the tag of its version when that has none; a game's main
    moves only when the engine commit the PC branch records is on the engine's origin, so another PC that takes it finds it."""
    path = layout.root
    row = repo_row(layout, pc)
    if row["problem"]:
        row["done"] = False
    elif row["origin_main"] and not is_ancestor(path, row["origin_main"], row["pc_head"]):
        row |= {"done": False, "problem": f"{pc} lacks {REMOTE}/{MAIN}: merge it first"}
    elif layout.game_mode and not row["pointer_on_origin"]:
        row |= {"done": False, "problem": f"the engine commit {pc} records is on no branch of the engine's {REMOTE}: push "
                                          f"{KIT}/'s {layout.kit_branch(pc)} (pushes), fetch here, then advance"}
    elif row["main_head"] == row["pc_head"]:
        row |= {"done": True, "moved": False}
    elif row["main_head"] and not row["main_behind_pc"]:
        row |= {"done": False, "problem": f"{MAIN} has commits {pc} lacks: merge {MAIN} into {pc} first"}
    else:
        git(path, "update-ref", f"refs/heads/{MAIN}", row["pc_head"], *([row["main_head"]] if row["main_head"] else []))
        row = repo_row(layout, pc) | {"done": True, "moved": True, "was": row["main_head"]}
    if row["done"] and not layout.game_mode and row.get("main_head"):
        made = not row.get("tagged")
        row["tag"] = tag_main(path)
        row["tag_made"] = bool(made and row["tag"])
    return {"rows": [row]}


def adopt(layout: Layout, pc: str) -> dict:
    """The PC branch from main, which must be checked out and clean. A PC branch that exists already is taken when main holds
    it (it is fast-forwarded) or it holds main (switched to); a repository on it is left as it is. From a game its engine/ is
    put on the game branch at the commit it stands on, so no pointer moves."""
    path = layout.root
    row: dict = {"repo": layout.name, "pc": pc, "problem": "", "done": False}
    current, main_head, pc_head = on(path), rev(path, f"refs/heads/{MAIN}"), rev(path, f"refs/heads/{pc}")
    if current == pc:
        row |= {"done": True, "state": "already"}
    elif current != MAIN:
        row["problem"] = f"on {current or 'a detached commit'}: switch to {MAIN} (or finish that branch) first"
    elif changes(path):
        row["problem"] = "uncommitted changes: commit them first"
    elif pc_head and is_ancestor(path, main_head, pc_head):
        git(path, "switch", "-q", pc)
        row |= {"done": True, "state": "switched"}
    elif pc_head and is_ancestor(path, pc_head, main_head):
        git(path, "update-ref", f"refs/heads/{pc}", main_head, pc_head)
        git(path, "switch", "-q", pc)
        row |= {"done": True, "state": "fast-forward"}
    elif pc_head:
        row["problem"] = f"{pc} and {MAIN} have diverged: merge them by hand after a look"
    elif rev(path, f"refs/remotes/{REMOTE}/{pc}"):
        row["problem"] = f"{REMOTE}/{pc} exists: this PC's branch is on the remote already, take it by hand after a look"
    else:
        git(path, "switch", "-q", "-c", pc)
        row |= {"done": True, "state": "made"}
    if layout.game_mode and not row["problem"]:
        row["kit"] = adopt_submodule(path, layout.kit_branch(pc))
        if row["kit"]["problem"]:
            row["problem"] = row["kit"]["problem"]
    return {"rows": [row]}


def adopt_submodule(game: Path, branch: str) -> dict:
    """engine/ onto the game branch at the commit it stands on (from main, the PC branch of the old model or a detached
    commit), and without the old push guard: the game branch is pushed from engine/."""
    sub = game / KIT
    row: dict = {"game": game.name, "path": KIT, "branch": branch, "problem": ""}
    if not (sub / ".git").exists():
        return row | {"problem": f"{game.name}/{KIT} is not checked out"}
    if git(sub, "config", "--local", "--get", f"remote.{REMOTE}.pushurl", check=False).startswith(PUSH_GUARD):
        git(sub, "config", "--local", "--unset", f"remote.{REMOTE}.pushurl")
        row["push_guard"] = "removed"
    if on(sub) == branch:
        return row | {"state": "already"}
    if git(sub, "status", "--porcelain"):
        return row | {"problem": f"{KIT}/ has uncommitted changes"}
    head, existing = rev(sub, "HEAD"), rev(sub, f"refs/heads/{branch}")
    remote = rev(sub, f"refs/remotes/{REMOTE}/{branch}")
    if not existing and remote and not is_ancestor(sub, remote, head):
        return row | {"problem": f"{REMOTE}/{branch} exists and {KIT}/ lacks it: take it by hand after a look"}
    if not existing:
        git(sub, "switch", "-q", "-c", branch)
        return row | {"state": "made"}
    if existing == head:
        git(sub, "switch", "-q", branch)
        return row | {"state": "switched"}
    if is_ancestor(sub, existing, head):
        git(sub, "update-ref", f"refs/heads/{branch}", head, existing)
        git(sub, "switch", "-q", branch)
        return row | {"state": "fast-forward"}
    return row | {"problem": f"{KIT}/'s {branch} is at {existing[:8]}, it stands on {head[:8]}: switch by hand after a look"}


PUSHABLE = ("ahead", "new")  # the states of a ref a plain push sends; any other is left alone (never --force)


def push_entry(repo: Path, name: str, ref: str, kind: str = "branch") -> dict:
    return {"repo": name, "dir": str(repo), "ref": ref, "kind": kind, "ahead": None, "behind": None, "state": "", "reason": "",
            "command": f"git -C {repo} push {REMOTE} {ref}"}


def branch_entry(repo: Path, name: str, branch: str) -> dict:
    """One branch against origin as the last fetch saw it. `ahead` is null for a branch origin lacks; `diverged` and `behind`
    are never pushed: origin has commits the branch lacks, which /sync merges first."""
    entry = push_entry(repo, name, branch)
    local, remote = rev(repo, f"refs/heads/{branch}"), rev(repo, f"refs/remotes/{REMOTE}/{branch}")
    if not local:
        return entry | {"state": "skip", "reason": f"no branch {branch}"}
    if not remote:
        return entry | {"state": "new", "reason": f"{REMOTE} has no {branch}"}
    entry |= {"ahead": count(repo, remote, local), "behind": count(repo, local, remote)}
    if entry["behind"] and entry["ahead"]:
        return entry | {"state": "diverged", "reason": f"{REMOTE}/{branch} has commits {branch} lacks: merge it with /sync"}
    if entry["behind"]:
        return entry | {"state": "behind", "reason": f"{REMOTE}/{branch} is ahead: nothing to push, /sync takes it"}
    return entry | {"state": "ahead" if entry["ahead"] else "ok"}


def push_plan(layout: Layout, pc: str) -> list[dict]:
    """Every ref /sync keeps, in the order to push: a game's engine/ branch before the game (its main points into it), the
    engine's main before its tag. A ref with nothing to push is listed too (`ok`, `behind`, `diverged`, `skip`)."""
    path, name = layout.root, layout.name
    entries = []
    if layout.game_mode:
        sub, kit_name, branch = path / KIT, f"{name}/{KIT}", layout.kit_branch(pc)
        if not (sub / ".git").exists():
            entries.append(push_entry(sub, kit_name, branch) | {"state": "skip", "reason": f"{name}/{KIT} is not checked out"})
        else:
            entry = branch_entry(sub, kit_name, branch)
            pushurl = git(sub, "config", "--local", "--get", f"remote.{REMOTE}.pushurl", check=False)
            if pushurl.startswith(PUSH_GUARD) and entry["state"] in PUSHABLE:
                entry |= {"state": "skip", "reason": f"{KIT}/ still has the old push guard: run adopt from {name}"}
            entries.append(entry)
    entries.append(branch_entry(path, name, MAIN))
    if not layout.game_mode:
        main_head = rev(path, f"refs/heads/{MAIN}")
        entries += [push_entry(path, name, tag, "tag") | {"state": "new", "reason": f"{REMOTE} has no tag {tag}"}
                    for tag in tags(path)
                    if main_head and not git(path, "rev-parse", "-q", "--verify", f"{ORIGIN_TAGS}{tag}", check=False)
                    and is_ancestor(path, tag, main_head)]
    entries.append(branch_entry(path, name, pc))
    return entries


def pushes(layout: Layout, pc: str) -> list[str]:
    """The commands of the plan's refs that a plain push sends, in its order."""
    return [entry["command"] for entry in push_plan(layout, pc) if entry["state"] in PUSHABLE]


def plan_report(repos: list[Path]) -> dict:
    """`pushes --json` over the checkouts given, in their order: the repositories the caller picked and no other. A folder
    that is no engine or game checkout is one `skip` entry, so the others are still listed."""
    report: dict = {"pc": "", "refs": []}
    for repo in repos:
        try:
            layout = Layout(repo.resolve())
            pc = pc_branch(layout.root)
        except SyncError as error:
            report["refs"].append(push_entry(repo, repo.name, "") | {"state": "skip", "reason": str(error), "command": ""})
            continue
        report["pc"] = report["pc"] or pc
        report["refs"] += push_plan(layout, pc)
    return report


def kit_text(kit: dict) -> str:
    if kit.get("problem"):
        return f"REFUSED: {kit['problem']}"
    keys = ("branch", "state", "on_origin", "unpushed", "tag", "behind_tag", "pointer_moved", "push_guard")
    return ", ".join(f"{key} {kit[key]}" for key in keys if key in kit)


def line(row: dict) -> str:
    text = f"{row.get('repo', ''):<24}"
    if row.get("problem"):
        text += f" REFUSED: {row['problem']}"
    else:
        parts = []
        if "to_take" in row:
            parts.append(f"{REMOTE}/{MAIN} brings {row['to_take']}")
        if "to_give" in row:
            parts.append(f"{MAIN} gets {row['to_give']}")
        if row.get("version"):
            parts.append(f"version {row['version']}" + ("" if row.get("tagged") or row.get("tag") else " (no tag)"))
        for key in ("state", "moved", "tag"):
            if key in row:
                parts.append(f"{key} {row[key]}")
        if row.get("pointer_on_origin") is False:
            parts.append(f"the pointer is on no branch of the engine's {REMOTE}")
        text += " " + ", ".join(parts)
    if row.get("kit"):
        text += f"\n  {KIT}/: " + kit_text(row["kit"])
    for branch in row.get("game_branches", []):
        text += f"\n  {branch['branch']:<32} ahead {branch['ahead']}, behind {branch['behind']}, {len(branch['files'])} files"
    for path, names in (row.get("overlaps") or {}).items():
        text += f"\n  overlap {path}: {', '.join(names)}"
    return text


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("command", choices=["status", "fetch", "follow", "take", "advance", "adopt", "pushes"])
    parser.add_argument("--repo", type=Path, action="append",
                        help="the engine's checkout or a game's root (default: here); pushes takes several, in their order")
    parser.add_argument("--tag", default="", help="take: the version tag (default: the newest engine/ has)")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)
    repos = args.repo or [Path.cwd()]
    if args.command == "pushes" and args.json:
        print(json.dumps(plan_report(repos), indent=2))
        return EXIT_OK
    try:
        if len(repos) > 1 and args.command != "pushes":
            raise SyncError(f"{args.command} works one repository: one --repo")
        if args.command == "pushes":
            lines = []
            for repo in repos:
                layout = Layout(repo.resolve())
                lines += pushes(layout, pc_branch(layout.root))
            print("\n".join(lines))
            return EXIT_OK
        layout = Layout(repos[0].resolve())
        pc = pc_branch(layout.root)
        if args.command in ("follow", "take") and not layout.game_mode:
            raise SyncError(f"{args.command} runs from a game's root: the engine's /sync moves no game")
        if args.tag and (args.command != "take" or not TAG_RE.fullmatch(args.tag)):
            raise SyncError("--tag goes with take, as v<X.Y.Z>")
        if args.command == "take":
            report = take(layout, pc, args.tag)
        else:
            report = {"status": status, "fetch": fetch, "follow": follow, "advance": advance, "adopt": adopt}[args.command](layout, pc)
    except SyncError as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_ERROR
    rows = report["rows"]
    if args.json:
        print(json.dumps({"pc": pc, "mode": "game" if layout.game_mode else "engine", "rows": rows}, indent=2))
    else:
        print(f"PC branch: {pc}")
        for row in rows:
            print(line(row))
    refused = any(row.get("problem") or (row.get("kit") or {}).get("problem") for row in rows)
    return EXIT_REFUSED if refused else EXIT_OK


if __name__ == "__main__":
    raise SystemExit(main())
