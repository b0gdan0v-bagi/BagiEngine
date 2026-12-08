#!/usr/bin/env python3
"""The git side of the skill `/sync`: a PC's branch `<user>/<pc>` and `main`, one repository per run.

Each repository syncs itself. Run from the engine's main checkout it works the engine alone, and reads the game folders beside it
that carry the engine as the submodule `engine` and that the engine's local git config lets take part, only to bring the engine
work of their `engine/` into the engine (`collect`). Run from a game's root it works that game and its `engine/`, against the
engine's origin as `engine/` itself fetches it: a game's `main` is a showcase whose pointer always names a commit of the engine's
`origin/main`, so any PC that takes it finds its engine; a game takes a newer engine only when asked (`take`). The skill merges;
this helper reads the state and makes only the moves that cannot lose work:

    pc_sync.py status   [--json]   the repository: its branch, clean or not, what origin's main has that the PC branch has not
                                   and back; from the engine every game's engine/ against the engine's PC branch, from a game
                                   its engine/ against the engine's origin/main
    pc_sync.py fetch    [--json]   `git fetch origin` in the repository, and in a game's engine/ (read only), then status
    pc_sync.py collect  [--json]   the engine: the PC branch of every game's engine/ -> the engine's: a fast-forward when it is
                                   one, else the ref refs/sync/<game> for the skill to merge
    pc_sync.py follow   [--json]   a game: its engine/ -> the commit the game records (fast-forward only); in a merge whose only
                                   conflict is the pointer, the newer side when one holds the other, staged
    pc_sync.py take     [--json]   a game: its engine/ -> the engine's origin/main (fast-forward only); the pointer is the skill's
    pc_sync.py advance  [--json]   local main -> the PC branch (fast-forward only, and only when it holds origin's main; in a
                                   game only when the engine commit it records is on the engine's origin/main)
    pc_sync.py adopt    [--json]   the move of this PC: the PC branch from main (an existing one is taken when one of the two
                                   holds the other); from a game also in its engine/, at the commit it stands on
    pc_sync.py pushes              one `git -C <repo> push origin <branch>` line per main or PC branch ahead of origin

The PC name: the environment's BAGI_USER and BAGI_PC, else `git config --global bagi.user` and `bagi.pc`, else the `.env` of the
checkout (the rule of the BagiTodo CLI, so the loop and this helper agree). Nothing is pushed, pulled, reset or forced here. Standard library only. Exit codes: 0 done, 2 refused (the row's problem), 1 an error.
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
SYNC_REF = "refs/sync/"  # where `collect` leaves a game's engine branch that the engine's cannot fast-forward to
CONFIG_GAME = "pc-sync.game"  # a game folder beside the engine that takes part (multi-valued, local config of the engine)
CONFIG_EXCLUDE = "pc-sync.exclude"  # one that stays out
CONFIG_CHANGELOG_DRIVER = "merge.bagi-changelog.driver"  # set by `changelog.py install-driver`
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


class Layout:
    """The repository one run works: the engine (with the games whose engine/ it collects from) or one game."""

    def __init__(self, start: Path):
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
        self.games: dict[str, Path] = {}
        self.excluded: list[str] = []
        self.undecided: list[str] = []
        if self.game_mode:
            self.name = self.root.name
            return
        self.name = KIT
        take = set(git(self.root, "config", "--local", "--get-all", CONFIG_GAME, check=False).split("\n")) - {""}
        leave = set(git(self.root, "config", "--local", "--get-all", CONFIG_EXCLUDE, check=False).split("\n")) - {""}
        for folder in sorted(self.root.parent.iterdir(), key=lambda path: path.name):
            if folder == self.root or not (folder / ".git").exists() or not carries_engine(folder):
                continue
            if folder.name in leave:
                self.excluded.append(folder.name)
            elif folder.name in take:
                self.games[folder.name] = folder
            else:
                self.undecided.append(folder.name)


def repo_row(layout: Layout, pc: str) -> dict:
    """The repository, read without changing anything; a game's row also reads its engine/ against the engine's origin."""
    name, path = layout.name, layout.root
    row: dict = {"repo": name, "path": str(path), "main": MAIN, "pc": pc, "on": on(path), "problem": ""}
    row["dirty"] = changes(path)
    row["pc_head"] = rev(path, f"refs/heads/{pc}")
    row["main_head"] = rev(path, f"refs/heads/{MAIN}")
    row["origin_main"] = rev(path, f"refs/remotes/{REMOTE}/{MAIN}")
    row["origin_pc"] = rev(path, f"refs/remotes/{REMOTE}/{pc}")
    if not layout.game_mode:
        row["changelog_driver"] = bool(git(path, "config", "--local", "--get", CONFIG_CHANGELOG_DRIVER, check=False))
    else:
        row["kit"] = submodule_row(path, pc, None)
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


def in_branch(engine: Path, commit: str, branch: str) -> bool:
    tip = rev(engine, f"refs/heads/{branch}")
    return bool(tip and rev(engine, commit) and is_ancestor(engine, commit, tip))


def recorded(game: Path, ref: str) -> str:
    """The engine commit a commit of the game records (its gitlink at `engine`)."""
    entry = git(game, "ls-tree", ref, KIT, check=False).split()
    return entry[2] if len(entry) > 2 else ""


def on_origin(sub: Path, commit: str) -> bool:
    """Whether the engine's origin/main, as engine/ last fetched it, holds the commit: what makes a pointer fit for main."""
    tip = rev(sub, f"refs/remotes/{REMOTE}/{MAIN}") if (sub / ".git").exists() else ""
    return bool(tip and commit and rev(sub, commit) and is_ancestor(sub, commit, tip))


def submodule_row(game: Path, pc: str, engine: Path | None) -> dict:
    """A game's engine/. From the engine (`engine` given): against the engine's PC branch (`in_kit`: collect has nothing to
    bring) and its main (`in_main`, `behind_main`). From the game: against origin/main of engine/ itself (`on_origin`: take can
    fast-forward; `behind_origin`: what take brings)."""
    sub = game / KIT
    row: dict = {"game": game.name, "path": KIT, "problem": ""}
    if not (sub / ".git").exists():
        return row | {"problem": f"{game.name}/{KIT} is not checked out"}
    row["on"] = on(sub)
    row["head"] = rev(sub, "HEAD")
    row["dirty"] = bool(git(sub, "status", "--porcelain"))
    pointer = git(game, "ls-tree", "HEAD", KIT).split()
    row["pointer"] = pointer[2] if len(pointer) > 2 else ""
    row["pointer_moved"] = row["pointer"] != row["head"]
    if engine is not None:
        row["in_kit"] = in_branch(engine, row["head"], pc)
        row["in_main"] = in_branch(engine, row["head"], MAIN)
        if row["in_main"]:
            row["behind_main"] = count(engine, row["head"], MAIN)
    else:
        row["on_origin"] = on_origin(sub, row["head"])
        if row["on_origin"]:
            row["behind_origin"] = count(sub, row["head"], f"refs/remotes/{REMOTE}/{MAIN}")
    if row["on"] != pc:
        row["problem"] = f"{KIT}/ is on {row['on'] or 'a detached commit'}, not on {pc}"
    elif row["dirty"]:
        row["problem"] = f"{KIT}/ has uncommitted changes"
    return row


def kits(layout: Layout, pc: str) -> list[dict]:
    """From the engine: every game's engine/ that collect reads."""
    return [submodule_row(game, pc, layout.root) for game in layout.games.values()]


def status(layout: Layout, pc: str) -> dict:
    return {"rows": [repo_row(layout, pc)], "kits": [] if layout.game_mode else kits(layout, pc)}


def fetch(layout: Layout, pc: str) -> dict:
    path = layout.root
    if not git(path, "remote", "get-url", REMOTE, check=False):
        return {"rows": [{"repo": layout.name, "problem": f"no remote {REMOTE}"}], "kits": []}
    folders = [path, *([path / KIT] if layout.game_mode and (path / KIT / ".git").exists() else [])]
    for folder in folders:  # a game's engine/ too: its origin is the engine's, which a game's main must point into
        done = subprocess.run(["git", "-C", str(folder), "fetch", REMOTE], capture_output=True, text=True, encoding="utf-8")
        if done.returncode != 0:
            return {"rows": [{"repo": layout.name, "problem": f"fetch of {folder.name} failed: {done.stderr.strip()}"}], "kits": []}
    report = status(layout, pc)
    report["rows"][0]["fetched"] = True
    return report


def collect(layout: Layout, pc: str) -> dict:
    """Every game's engine PC branch into the engine's checkout. A fast-forward moves the engine's branch (it is checked out
    and clean); a branch that diverged is left at refs/sync/<game> for the skill's merge."""
    engine = layout.root
    rows = []
    for name, game in layout.games.items():
        row = submodule_row(game, pc, engine)
        if row["problem"]:
            rows.append(row | {"done": False})
            continue
        kit_pc = rev(engine, f"refs/heads/{pc}")
        git(engine, "fetch", "--no-tags", str(game / KIT), f"+refs/heads/{pc}:{SYNC_REF}{name}")
        head = row["head"]
        if head == kit_pc or is_ancestor(engine, head, kit_pc):
            git(engine, "update-ref", "-d", f"{SYNC_REF}{name}")
            rows.append(row | {"done": True, "state": "has it"})
        elif is_ancestor(engine, kit_pc, head):
            git(engine, "merge", "--ff-only", "-q", f"{SYNC_REF}{name}")
            git(engine, "update-ref", "-d", f"{SYNC_REF}{name}")
            rows.append(row | {"done": True, "state": "fast-forward", "was": kit_pc})
        else:
            titles = git(engine, "log", "--format=%s", "--no-merges", f"{kit_pc}..{head}").splitlines()[:20]
            rows.append(row | {"done": True, "state": "diverged", "ref": f"{SYNC_REF}{name}", "titles": titles})
    return {"rows": [], "kits": rows}


def follow(layout: Layout, pc: str) -> dict:
    """The game's engine/ to the commit the game records, after its merge of origin's main (git moves the gitlink, not the
    submodule's checkout). In a merge whose pointer conflicts, the newer side when one holds the other is staged: both sides
    are commits of the engine, so the newer holds the older's work. Only fast-forwards: engine/ with work the recorded commit
    lacks is refused (the engine's /sync, its push, then take here)."""
    game, sub = layout.root, layout.root / KIT
    row: dict = {"repo": layout.name, "pc": pc, "problem": "", "done": False}
    kit = submodule_row(game, pc, None)
    sides = {int(entry.split()[2]): entry.split()[1] for entry in git(game, "ls-files", "-u", "--", KIT).splitlines()}
    if on(game) != pc:
        row["problem"] = f"on {on(game) or 'a detached commit'}, not on {pc}"
    elif kit["problem"]:
        row["problem"] = kit["problem"]
    if row["problem"]:
        return {"rows": [row | {"kit": kit}], "kits": []}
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
            row["problem"] = f"both sides moved the pointer apart ({ours[:8]}, {theirs[:8]}): merge --abort, then /sync engine"
        row["conflict"] = True
    else:
        target = git(game, "ls-files", "-s", "--", KIT).split()[1]
    head = kit["head"]
    if not row["problem"]:
        if not rev(sub, target):
            row["problem"] = f"{KIT}/ lacks {target[:8]}: fetch, or the PC that recorded it has not pushed the engine's {MAIN}"
        elif head != target and not is_ancestor(sub, head, target):
            row["problem"] = (f"{KIT}/ has commits {target[:8]} lacks: the engine's /sync (collect), push its {MAIN}, then take here")
    if row["problem"]:
        return {"rows": [row | {"kit": kit}], "kits": []}
    if head != target:
        git(sub, "merge", "--ff-only", "-q", target)
    if sides:
        git(game, "add", KIT)
    return {"rows": [row | {"done": True, "moved": head != target, "was": head, "kit": submodule_row(game, pc, None)}], "kits": []}


def take(layout: Layout, pc: str) -> dict:
    """The game's engine/ to the engine's origin/main as engine/ last fetched it, fast-forward only: only a commit there is fit
    for the game's main. The game then shows `engine` modified: its migration and pointer commit are the skill's."""
    row = repo_row(layout, pc)
    kit = row["kit"]
    if row["problem"]:
        return {"rows": [row | {"done": False}], "kits": []}
    sub = layout.root / KIT
    tip = rev(sub, f"refs/remotes/{REMOTE}/{MAIN}")
    if not tip:
        row["problem"] = f"{KIT}/ has no {REMOTE}/{MAIN}: fetch first"
    elif not kit["on_origin"]:
        row["problem"] = f"{KIT}/ has commits the engine's {REMOTE}/{MAIN} lacks: the engine's /sync (collect), push its {MAIN}, fetch here"
    if row["problem"]:
        return {"rows": [row | {"done": False}], "kits": []}
    if kit["head"] == tip:
        return {"rows": [row | {"done": True, "moved": False}], "kits": []}
    git(sub, "merge", "--ff-only", "-q", tip)
    return {"rows": [repo_row(layout, pc) | {"problem": "", "done": True, "moved": True, "was": kit["head"]}], "kits": []}


def advance(layout: Layout, pc: str) -> dict:
    """Local main to the PC branch: only a fast-forward, and only when the PC branch already holds origin's main (else the
    push of main would be refused); in a game only when the engine commit the PC branch records is on the engine's origin/main,
    so another PC that takes the game's main finds its engine."""
    path = layout.root
    row = repo_row(layout, pc)
    if row["problem"]:
        row["done"] = False
    elif row["origin_main"] and not is_ancestor(path, row["origin_main"], row["pc_head"]):
        row |= {"done": False, "problem": f"{pc} lacks {REMOTE}/{MAIN}: merge it first"}
    elif layout.game_mode and not row["pointer_on_origin"]:
        row |= {"done": False, "problem": f"the engine commit {pc} records is not on the engine's {REMOTE}/{MAIN}: push the "
                                          f"engine's {MAIN}, fetch here, then advance"}
    elif row["main_head"] == row["pc_head"]:
        row |= {"done": True, "moved": False}
    elif row["main_head"] and not row["main_behind_pc"]:
        row |= {"done": False, "problem": f"{MAIN} has commits {pc} lacks: merge {MAIN} into {pc} first"}
    else:
        git(path, "update-ref", f"refs/heads/{MAIN}", row["pc_head"], *([row["main_head"]] if row["main_head"] else []))
        row = repo_row(layout, pc) | {"done": True, "moved": True, "was": row["main_head"]}
    return {"rows": [row], "kits": []}


def adopt(layout: Layout, pc: str) -> dict:
    """The PC branch from main, which must be checked out and clean. A PC branch that exists already is taken when main holds
    it (it is fast-forwarded) or it holds main (switched to); a repository on it is left as it is. From a game its engine/ gets
    the PC branch at the commit it stands on, so no pointer moves."""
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
        row["kit"] = adopt_submodule(path, pc)
        if row["kit"]["problem"]:
            row["problem"] = row["kit"]["problem"]
    return {"rows": [row], "kits": []}


def adopt_submodule(game: Path, pc: str) -> dict:
    sub = game / KIT
    row: dict = {"game": game.name, "path": KIT, "problem": ""}
    if not (sub / ".git").exists():
        return row | {"problem": f"{game.name}/{KIT} is not checked out"}
    if on(sub) == pc:
        return row | {"state": "already"}
    if git(sub, "status", "--porcelain"):
        return row | {"problem": f"{KIT}/ has uncommitted changes"}
    head, existing = rev(sub, "HEAD"), rev(sub, f"refs/heads/{pc}")
    if not existing:
        git(sub, "switch", "-q", "-c", pc)
        return row | {"state": "made"}
    if existing == head:
        git(sub, "switch", "-q", pc)
        return row | {"state": "switched"}
    if is_ancestor(sub, existing, head):
        git(sub, "update-ref", f"refs/heads/{pc}", head, existing)
        git(sub, "switch", "-q", pc)
        return row | {"state": "fast-forward"}
    return row | {"problem": f"{KIT}/'s {pc} is at {existing[:8]}, it stands on {head[:8]}: switch by hand after a look"}


def pushes(layout: Layout, pc: str) -> list[str]:
    lines = []
    path = layout.root
    for branch in (MAIN, pc):
        local, remote = rev(path, f"refs/heads/{branch}"), rev(path, f"refs/remotes/{REMOTE}/{branch}")
        if local and local != remote and (not remote or is_ancestor(path, remote, local)):
            lines.append(f"git -C {path} push {REMOTE} {branch}")
    return lines


def kit_text(kit: dict) -> str:
    if kit.get("problem"):
        return f"REFUSED: {kit['problem']}"
    keys = ("state", "in_kit", "in_main", "behind_main", "on_origin", "behind_origin", "pointer_moved")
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
        for key in ("state", "moved"):
            if key in row:
                parts.append(f"{key} {row[key]}")
        if row.get("pointer_on_origin") is False:
            parts.append(f"the pointer is not on the engine's {REMOTE}/{MAIN}")
        text += " " + ", ".join(parts)
    if row.get("kit"):
        text += f"\n  {KIT}/: " + kit_text(row["kit"])
    return text


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("command", choices=["status", "fetch", "collect", "follow", "take", "advance", "adopt", "pushes"])
    parser.add_argument("--repo", type=Path, default=Path.cwd(), help="the engine's checkout or a game's root (default: here)")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)
    try:
        layout = Layout(args.repo.resolve())
        pc = pc_branch(layout.root)
        if args.command == "collect":
            if layout.game_mode:
                raise SyncError("collect runs from the engine's checkout: a game takes the engine with take")
            if on(layout.root) != pc or changes(layout.root):
                raise SyncError(f"the engine must be on {pc} and clean")
        if args.command in ("follow", "take") and not layout.game_mode:
            raise SyncError(f"{args.command} runs from a game's root: the engine's /sync moves no game")
        if args.command == "pushes":
            print("\n".join(pushes(layout, pc)))
            return EXIT_OK
        action = {"status": status, "fetch": fetch, "collect": collect, "follow": follow, "take": take, "advance": advance,
                  "adopt": adopt}
        report = action[args.command](layout, pc)
    except SyncError as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_ERROR
    rows, kit_rows = report["rows"], report["kits"]
    if args.json:
        print(json.dumps({"pc": pc, "mode": "game" if layout.game_mode else "engine", "excluded": layout.excluded,
                          "undecided": layout.undecided, "rows": rows, "kits": kit_rows}, indent=2))
    else:
        print(f"PC branch: {pc}")
        for row in rows:
            print(line(row))
        for kit in kit_rows:
            print(f"{kit['game'] + '/' + KIT:<24} " + kit_text(kit))
        if layout.undecided:
            print(f"undecided (git config --local --add {CONFIG_GAME} or {CONFIG_EXCLUDE} <folder>): {', '.join(layout.undecided)}")
    refused = any(row.get("problem") or (row.get("kit") or {}).get("problem") for row in rows + kit_rows)
    return EXIT_REFUSED if refused else EXIT_OK


if __name__ == "__main__":
    raise SystemExit(main())
