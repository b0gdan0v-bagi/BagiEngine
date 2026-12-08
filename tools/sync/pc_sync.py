#!/usr/bin/env python3
"""The git side of the skill `/sync`: a PC's branch `<user>/<pc>` and `main` in the engine and the games beside it.

Run from the engine's main checkout, it works the engine (the kit) and every game folder beside it that carries the engine as
the submodule `engine` and that the engine's local git config lets take part; run from a game's root, only that game's own
branches (never its `engine/`). The skill merges and runs the tests; this helper reads the state and makes only the moves
that cannot lose work:

    pc_sync.py status   [--json]   every repository: its branch, clean or not, what origin's main has that the PC branch has
                                   not and back; every game's engine/: its branch and whether the engine's PC branch has it
    pc_sync.py fetch    [--json]   `git fetch origin` in every repository (read only)
    pc_sync.py collect  [--json]   the PC branch of every game's engine/ -> the engine's: a fast-forward when it is one, else
                                   the ref refs/sync/<game> for the skill to merge
    pc_sync.py deliver  [--json]   the engine's PC branch -> every game's engine/ (fast-forward only)
    pc_sync.py advance  [--json]   local main -> the PC branch (fast-forward only, and only when it holds origin's main)
    pc_sync.py adopt    [--json]   the move of this PC: the PC branch from main in every repository (an existing one is taken
                                   when one of the two holds the other) and from the current commit in every engine/
    pc_sync.py pushes              one `git -C <repo> push origin <branch>` line per main or PC branch ahead of origin

`--only <name>` (repeatable) limits a command to those repositories: `engine` or a game's folder name. The PC name: the
environment's BAGI_USER and BAGI_PC, else `git config --global bagi.user` and `bagi.pc`, else the `.env` of the checkout (the
rule of the BagiTodo CLI, so the loop and this helper agree). Nothing is pushed, pulled, reset or forced here. Standard
library only. Exit codes: 0 done, 2 a repository was refused (the others are done), 1 an error.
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
KIT = "engine"  # the engine's name in rows and `--only`, and the path of its submodule in a game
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
    """The repositories one run works: the engine and its games, or one game alone."""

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
        self.engine = None if self.game_mode else self.root
        self.games: dict[str, Path] = {}
        self.excluded: list[str] = []
        self.undecided: list[str] = []
        if self.game_mode:
            self.games[self.root.name] = self.root
            return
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

    def repos(self, only: list[str] | None) -> list[tuple[str, Path]]:
        listed = ([(KIT, self.engine)] if self.engine else []) + list(self.games.items())
        unknown = sorted(set(only or ()) - {name for name, _ in listed})
        if unknown:
            raise SyncError(f"--only {', '.join(unknown)}: not one of {', '.join(name for name, _ in listed)}")
        return [(name, path) for name, path in listed if not only or name in only]


def repo_row(name: str, path: Path, pc: str, engine: Path | None) -> dict:
    """One repository, read without changing anything; `engine` given, a game's row also reads its engine/ against it."""
    row: dict = {"repo": name, "path": str(path), "main": MAIN, "pc": pc, "on": on(path), "problem": ""}
    row["dirty"] = changes(path)
    row["pc_head"] = rev(path, f"refs/heads/{pc}")
    row["main_head"] = rev(path, f"refs/heads/{MAIN}")
    row["origin_main"] = rev(path, f"refs/remotes/{REMOTE}/{MAIN}")
    row["origin_pc"] = rev(path, f"refs/remotes/{REMOTE}/{pc}")
    if name == KIT:
        row["changelog_driver"] = bool(git(path, "config", "--local", "--get", CONFIG_CHANGELOG_DRIVER, check=False))
    if not row["pc_head"]:
        row["problem"] = f"no branch {pc}: run adopt"
        return row
    if row["on"] != pc:
        row["problem"] = f"on {row['on'] or 'a detached commit'}, not on {pc}"
    elif row["dirty"]:
        row["problem"] = f"uncommitted changes: {', '.join(line[3:] for line in row['dirty'][:5])}"
    if row["origin_main"]:
        row["to_take"] = count(path, row["pc_head"], row["origin_main"])  # what the PC branch lacks of origin's main
    if row["main_head"]:
        row["to_give"] = count(path, row["main_head"], row["pc_head"])  # what main will get from the PC branch
        row["main_behind_pc"] = is_ancestor(path, row["main_head"], row["pc_head"])
    if row["origin_pc"] and not is_ancestor(path, row["origin_pc"], row["pc_head"]):
        row["problem"] = row["problem"] or f"{REMOTE}/{pc} has commits {pc} lacks: another clone pushed it, merge by hand"
    if engine is not None and name != KIT:
        row["kit"] = submodule_row(path, pc, engine)
    return row


def submodule_row(game: Path, pc: str, engine: Path | None) -> dict:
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
        kit_pc = rev(engine, f"refs/heads/{pc}")
        row["in_kit"] = bool(kit_pc and rev(engine, row["head"]) and is_ancestor(engine, row["head"], kit_pc))
    if row["on"] != pc:
        row["problem"] = f"{KIT}/ is on {row['on'] or 'a detached commit'}, not on {pc}"
    elif row["dirty"]:
        row["problem"] = f"{KIT}/ has uncommitted changes"
    return row


def status(layout: Layout, names: list[tuple[str, Path]], pc: str) -> list[dict]:
    return [repo_row(name, path, pc, layout.engine) for name, path in names]


def fetch(layout: Layout, names: list[tuple[str, Path]], pc: str) -> list[dict]:
    rows = []
    for name, path in names:
        if not git(path, "remote", "get-url", REMOTE, check=False):
            rows.append({"repo": name, "problem": f"no remote {REMOTE}"})
            continue
        done = subprocess.run(["git", "-C", str(path), "fetch", REMOTE], capture_output=True, text=True, encoding="utf-8")
        if done.returncode != 0:
            rows.append({"repo": name, "problem": f"fetch failed: {done.stderr.strip()}"})
            continue
        rows.append(repo_row(name, path, pc, layout.engine) | {"fetched": True})
    return rows


def games_of(names: list[tuple[str, Path]]) -> list[tuple[str, Path]]:
    return [(name, path) for name, path in names if name != KIT]


def collect(layout: Layout, names: list[tuple[str, Path]], pc: str) -> list[dict]:
    """Every game's engine PC branch into the engine's checkout. A fast-forward moves the engine's branch (it is checked out
    and clean); a branch that diverged is left at refs/sync/<game> for the skill's merge."""
    engine = layout.engine
    rows = []
    for name, game in games_of(names):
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
    return rows


def deliver(layout: Layout, names: list[tuple[str, Path]], pc: str) -> list[dict]:
    """The engine's PC branch into every game's engine/, fast-forward only. The game then shows `engine` modified: its tests
    and its pointer commit are the skill's."""
    engine = layout.engine
    kit_pc = rev(engine, f"refs/heads/{pc}")
    rows = []
    for name, game in games_of(names):
        row = submodule_row(game, pc, engine)
        if row["problem"]:
            rows.append(row | {"done": False})
            continue
        if row["head"] == kit_pc:
            rows.append(row | {"done": True, "moved": False})
            continue
        sub = game / KIT
        git(sub, "fetch", "--no-tags", str(engine), pc)
        if not is_ancestor(sub, row["head"], kit_pc):
            rows.append(row | {"done": False, "problem": f"{KIT}/ has commits the engine's {pc} lacks: collect first"})
            continue
        git(sub, "merge", "--ff-only", "-q", kit_pc)
        rows.append(submodule_row(game, pc, engine) | {"done": True, "moved": True, "was": row["head"]})
    return rows


def advance(layout: Layout, names: list[tuple[str, Path]], pc: str) -> list[dict]:
    """Local main to the PC branch: only a fast-forward, and only when the PC branch already holds origin's main (else the
    push of main would be refused)."""
    rows = []
    for name, path in names:
        row = repo_row(name, path, pc, None)
        if row["problem"]:
            rows.append(row | {"done": False})
            continue
        if row["origin_main"] and not is_ancestor(path, row["origin_main"], row["pc_head"]):
            rows.append(row | {"done": False, "problem": f"{pc} lacks {REMOTE}/{MAIN}: merge it first"})
            continue
        if row["main_head"] == row["pc_head"]:
            rows.append(row | {"done": True, "moved": False})
            continue
        if row["main_head"] and not row["main_behind_pc"]:
            rows.append(row | {"done": False, "problem": f"{MAIN} has commits {pc} lacks: merge {MAIN} into {pc} first"})
            continue
        git(path, "update-ref", f"refs/heads/{MAIN}", row["pc_head"], *([row["main_head"]] if row["main_head"] else []))
        rows.append(repo_row(name, path, pc, None) | {"done": True, "moved": True, "was": row["main_head"]})
    return rows


def adopt(layout: Layout, names: list[tuple[str, Path]], pc: str) -> list[dict]:
    """The PC branch in every repository, from main, which must be checked out and clean. A PC branch that exists already is
    taken when main holds it (it is fast-forwarded) or it holds main (switched to); a repository on it is left as it is.
    From the engine's checkout every game's engine/ gets the PC branch at the commit it stands on, so no pointer moves."""
    rows = []
    for name, path in names:
        row: dict = {"repo": name, "pc": pc, "problem": "", "done": False}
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
        if name != KIT and not layout.game_mode and not row["problem"]:
            row["kit"] = adopt_submodule(path, pc)
            if row["kit"]["problem"]:
                row["problem"] = row["kit"]["problem"]
        rows.append(row)
    return rows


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


def pushes(layout: Layout, names: list[tuple[str, Path]], pc: str) -> list[str]:
    lines = []
    for _, path in names:
        for branch in (MAIN, pc):
            local, remote = rev(path, f"refs/heads/{branch}"), rev(path, f"refs/remotes/{REMOTE}/{branch}")
            if local and local != remote and (not remote or is_ancestor(path, remote, local)):
                lines.append(f"git -C {path} push {REMOTE} {branch}")
    return lines


def line(row: dict) -> str:
    name = row.get("repo") or row.get("game", "")
    text = f"{name:<24}"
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
        if row.get("pointer_moved"):
            parts.append("the pointer is not committed")
        text += " " + ", ".join(parts)
    kit = row.get("kit")
    if kit:
        text += f"\n  {KIT}/: " + (f"REFUSED: {kit['problem']}" if kit.get("problem") else
                                   ", ".join(f"{key} {kit[key]}" for key in ("state", "in_kit", "pointer_moved") if key in kit))
    return text


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("command", choices=["status", "fetch", "collect", "deliver", "advance", "adopt", "pushes"])
    parser.add_argument("--repo", type=Path, default=Path.cwd(), help="the engine's checkout or a game's root (default: here)")
    parser.add_argument("--only", action="append", help="these repositories only: engine or a game's folder name")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)
    try:
        layout = Layout(args.repo.resolve())
        pc = pc_branch(layout.root)
        names = layout.repos(args.only)
        if args.command in ("collect", "deliver"):
            if layout.game_mode:
                raise SyncError(f"{args.command} runs from the engine's checkout: a game's /sync never touches {KIT}/")
            if on(layout.engine) != pc or changes(layout.engine):
                raise SyncError(f"the engine must be on {pc} and clean")
        if args.command == "pushes":
            print("\n".join(pushes(layout, names, pc)))
            return EXIT_OK
        action = {"status": status, "fetch": fetch, "collect": collect, "deliver": deliver, "advance": advance, "adopt": adopt}
        rows = action[args.command](layout, names, pc)
    except SyncError as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_ERROR
    if args.json:
        print(json.dumps({"pc": pc, "mode": "game" if layout.game_mode else "engine", "excluded": layout.excluded,
                          "undecided": layout.undecided, "rows": rows}, indent=2))
    else:
        print(f"PC branch: {pc}")
        for row in rows:
            print(line(row))
        if layout.undecided:
            print(f"undecided (git config --local --add {CONFIG_GAME} or {CONFIG_EXCLUDE} <folder>): {', '.join(layout.undecided)}")
    refused = any(row.get("problem") or (row.get("kit") or {}).get("problem") for row in rows)
    return EXIT_REFUSED if refused else EXIT_OK


if __name__ == "__main__":
    raise SystemExit(main())
