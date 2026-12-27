#!/usr/bin/env python3
"""
Find the `build/<preset>` folders of every checkout on this machine (the engine's main checkout, its worker folders and
linked worktrees, the games and their `engine/`, the alltests worktree) and say which are old or stale (tools/sweep/CLAUDE.md).

    python3 tools/sweep/build_sweep.py [--scan DIR ...] [--days N] [--apply | --dry-run] [--json]

Each folder gets its size, the age of its last use and a verdict, `keep: <why>` or `remove: <why>`; the report ends with the
sum that would be freed and, read only, the size of the CI and cache folders this tool never touches. The default run is a dry
run: nothing on the disk changes; `--apply` removes what the dry run marks `remove` and prunes dangling worktree registrations.
Standard library only.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path

ENGINE_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "dev"))

import dev  # noqa: E402  (default_preset: the preset a person builds by default)

PRESETS_FILE = "CMakePresets.json"
CACHE_FILE = "CMakeCache.txt"
BUILD_DIR = "build"
ENGINE_SUBDIR = "engine"
WORKERS_GLOB = "*.workers"
ALLTESTS_HOME_ENV = "BAGI_ALLTESTS_HOME"
ALLTESTS_WORKTREE = "worktree"
DEFAULT_DAYS = 14

KIND_MAIN = "main"
KIND_WORKER = "worker"
KIND_ENGINE = "engine"
KIND_ALLTESTS = "alltests"

TYPE_BUILD = "build"
TYPE_OTHER = "other"
TYPE_LINKED = "linked"
TYPE_PSEUDO = "pseudo"
PSEUDO_NAME = "."

KEEP = "keep"
REMOVE = "remove"

SECONDS_PER_DAY = 86400
BLOCK_BYTES = 512
GIT_TIMEOUT_SECONDS = 30
PROCESS_TIMEOUT_SECONDS = 60

# What a configure leaves directly in `build/` when it ran without a preset: the only names a sweep of that pseudo-entry may
# remove, because `build/` also holds folders of other tools (web-venv, perf).
PSEUDO_NAMES = (
    "CMakeCache.txt",
    "CMakeFiles",
    "build.ninja",
    "cmake_install.cmake",
    "compile_commands.json",
    ".ninja_log",
    ".ninja_deps",
    "CTestTestfile.cmake",
    "Testing",
)

# Entries whose mtime says the folder was used: a rebuild moves the ninja files, a test run moves Testing and bin.
USE_MARKERS = ("CMakeCache.txt", "build.ninja", ".ninja_log", "bin", "lib", "Testing")
BIN_DIR = "bin"

# Cache variables that hold a path the folder cannot work without.
CACHE_PATH_KEYS = (
    "CMAKE_TOOLCHAIN_FILE",
    "CMAKE_C_COMPILER",
    "CMAKE_CXX_COMPILER",
    "CMAKE_MAKE_PROGRAM",
    "CMAKE_COMMAND",
)
HOME_KEY = "CMAKE_HOME_DIRECTORY"
SYSTEM_FILE_GLOB = "CMakeFiles/*/CMakeSystem.cmake"
COMPILER_FILE_GLOB = "CMakeFiles/*/CMake*Compiler.cmake"
INCLUDE_RE = re.compile(r'^\s*include\("([^"]+)"\)', re.MULTILINE)
COMPILER_RE = re.compile(r'^\s*set\((CMAKE_\w+_COMPILER)\s+"([^"]*)"\)', re.MULTILINE)
PS_LINE_RE = re.compile(r"\s*(\d+)\s+(\d+)\s+(.*)")

# What the owner's CI and caches hold; only their size is printed.
CI_HOME = ".bagi-ci"
ALLTESTS_CACHE = Path(".cache") / "bagi-alltests"
WEB_DEPLOY_CACHE = Path(".cache") / "bagi-web-deploy"

RESULT_REMOVED = "removed"
RESULT_FAILED = "not removed"

EXIT_OK = 0
EXIT_ERROR = 1
EXIT_REFUSED = 2


# --- the checkouts ------------------------------------------------------------------------------------------


@dataclass(frozen=True)
class Checkout:
    path: Path
    kind: str
    # The worker folder this checkout belongs to (itself, or the folder around its engine/); None for the rest.
    session_root: Path | None = None


def has_presets(folder: Path) -> bool:
    return (folder / PRESETS_FILE).is_file()


def main_checkout_of(common_dir: Path) -> Path | None:
    """The folder that owns a `.git` (a submodule's git dir lives under `<game>/.git/modules/engine`)."""
    for folder in [common_dir, *common_dir.parents]:
        if folder.name == ".git":
            return folder.parent
    return None


def default_scan_parent() -> Path:
    """The parent of the main checkout of this engine; where the other checkouts and the `*.workers` folders sit."""
    try:
        result = subprocess.run(
            ["git", "-C", str(ENGINE_ROOT), "rev-parse", "--path-format=absolute", "--git-common-dir"],
            capture_output=True,
            text=True, encoding="utf-8", errors="replace",
            timeout=GIT_TIMEOUT_SECONDS,
        )
    except (OSError, subprocess.SubprocessError):
        return ENGINE_ROOT.parent
    if result.returncode == 0 and result.stdout.strip():
        main = main_checkout_of(Path(result.stdout.strip()))
        if main is not None:
            return main.parent
    return ENGINE_ROOT.parent


def alltests_home() -> Path:
    return Path(os.environ.get(ALLTESTS_HOME_ENV) or Path.home() / ALLTESTS_CACHE)


def linked_worktrees(main: Path) -> list[Path]:
    """The folders `git worktree list` names for a main checkout, the main one included."""
    try:
        result = subprocess.run(
            ["git", "-C", str(main), "worktree", "list", "--porcelain"],
            capture_output=True,
            text=True, encoding="utf-8", errors="replace",
            timeout=GIT_TIMEOUT_SECONDS,
        )
    except (OSError, subprocess.SubprocessError):
        return []
    if result.returncode != 0:
        return []
    return [Path(line[len("worktree "):]) for line in result.stdout.splitlines() if line.startswith("worktree ")]


def children_with_presets(parent: Path) -> list[Path]:
    try:
        children = sorted(parent.iterdir())
    except OSError:
        return []
    return [child for child in children if child.is_dir() and has_presets(child)]


def find_checkouts(scan_parents: list[Path], alltests_dir: Path) -> list[Checkout]:
    """Every folder with a CMakePresets.json that can have a `build/`: kind `main`, `worker`, `engine` or `alltests`."""
    found: dict[Path, Checkout] = {}

    def add(folder: Path, kind: str, session_root: Path | None = None) -> None:
        resolved = folder.resolve()
        if resolved not in found and resolved.is_dir() and has_presets(resolved):
            found[resolved] = Checkout(resolved, kind, resolved if kind == KIND_WORKER else session_root)

    mains: list[Path] = []
    for parent in scan_parents:
        for folder in children_with_presets(parent):
            add(folder, KIND_MAIN)
            mains.append(folder.resolve())
        try:
            workers_folders = sorted(parent.glob(WORKERS_GLOB))
        except OSError:
            workers_folders = []
        for workers in workers_folders:
            for folder in children_with_presets(workers):
                add(folder, KIND_WORKER)

    alltests_root = alltests_dir.resolve() if alltests_dir.exists() else alltests_dir
    for main in mains:
        if not (main / ".git").is_dir():
            continue
        for folder in linked_worktrees(main):
            kind = KIND_ALLTESTS if folder.is_relative_to(alltests_root) else KIND_WORKER
            add(folder, kind)

    try:
        alltests_worktrees = sorted(alltests_dir.glob(f"*/{ALLTESTS_WORKTREE}"))
    except OSError:
        alltests_worktrees = []
    for folder in alltests_worktrees:
        add(folder, KIND_ALLTESTS)

    for checkout in list(found.values()):
        engine = checkout.path / ENGINE_SUBDIR
        if engine.is_dir() and has_presets(engine):
            add(engine, KIND_ENGINE, checkout.session_root)
    return list(found.values())


# --- processes ----------------------------------------------------------------------------------------------


@dataclass(frozen=True)
class Process:
    pid: int
    ppid: int
    args: str
    cwd: str = ""


def run_text(command: list[str]) -> str:
    try:
        result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=PROCESS_TIMEOUT_SECONDS)
    except (OSError, subprocess.SubprocessError):
        return ""
    return result.stdout if result.returncode == 0 else ""


def read_processes() -> list[Process]:
    """The process table: `ps` for the command lines, `lsof` for the working folders; both best effort (neither on Windows).

    Tests replace this function; nothing else reads the table.
    """
    table: dict[int, Process] = {}
    for line in run_text(["ps", "-axww", "-o", "pid=,ppid=,args="]).splitlines():
        match = PS_LINE_RE.match(line)
        if match:
            pid = int(match.group(1))
            table[pid] = Process(pid, int(match.group(2)), match.group(3))
    pid = 0
    for line in run_text(["lsof", "-a", "-d", "cwd", "-Fpn"]).splitlines():
        if line.startswith("p") and line[1:].isdigit():
            pid = int(line[1:])
        elif line.startswith("n") and pid in table:
            table[pid] = Process(pid, table[pid].ppid, table[pid].args, line[1:])
    return list(table.values())


def own_pids(processes: list[Process]) -> set[int]:
    """This process and its ancestors: the shell and the agent session that started the sweep are not "using" anything."""
    parents = {process.pid: process.ppid for process in processes}
    pids: set[int] = set()
    pid = os.getpid()
    while pid and pid not in pids:
        pids.add(pid)
        pid = parents.get(pid, 0)
    return pids


class Busy:
    """Which processes work in a folder; built from the table without the sweeper and its ancestors."""

    def __init__(self, processes: list[Process]):
        ignored = own_pids(processes)
        self.processes = [process for process in processes if process.pid not in ignored]

    def uses(self, folder: Path) -> Process | None:
        """A process whose working folder or command line is inside `folder`."""
        names = {str(folder), str(folder.resolve())}
        for process in self.processes:
            if process.cwd and any(Path(process.cwd).is_relative_to(name) for name in names):
                return process
            for name in names:
                if re.search(re.escape(name) + r"(?=$|[/\s'\":;,])", process.args):
                    return process
        return None

    def session(self, root: Path) -> Process | None:
        """A process whose working folder is inside a worker folder: a loop or a person is working there."""
        for process in self.processes:
            if process.cwd and Path(process.cwd).is_relative_to(root):
                return process
        return None


def describe(process: Process) -> str:
    return f"{process.pid} {Path(process.args.split(' ', 1)[0]).name}"


# --- one build folder ---------------------------------------------------------------------------------------


@dataclass
class Entry:
    checkout: Checkout
    name: str
    path: Path
    type: str
    size: int
    last_use: float
    stale: str | None


@dataclass(frozen=True)
class Verdict:
    action: str
    reason: str


@dataclass
class Item:
    """A build folder with its verdict; `result` is filled by --apply."""

    entry: Entry
    verdict: Verdict
    result: str | None = None


@dataclass
class Plan:
    checkout: Checkout
    default: str | None
    items: list[Item]


def read_cache(path: Path) -> dict[str, str]:
    """`KEY:TYPE=VALUE` lines of a CMakeCache.txt as {KEY: VALUE}."""
    values: dict[str, str] = {}
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return values
    for line in text.splitlines():
        if not line or line.startswith(("//", "#")) or "=" not in line:
            continue
        key, _, value = line.partition("=")
        values[key.partition(":")[0]] = value
    return values


def missing_absolute(value: str) -> bool:
    """An absolute path that does not exist; a relative value (`clang++`) is found on PATH and is not judged."""
    return bool(value) and "${" not in value and Path(value).is_absolute() and not Path(value).exists()


def stale_reason(build_dir: Path, checkout: Path) -> str | None:
    """Why the folder can never build again as it is (a copy, or a toolchain that is gone); None when it is usable."""
    cache = read_cache(build_dir / CACHE_FILE)
    home = cache.get(HOME_KEY)
    if home:
        if not Path(home).exists():
            return f"{HOME_KEY} {home} is missing"
        if Path(home).resolve() != checkout.resolve():
            return f"{HOME_KEY} {home} is not {checkout} (a copied or moved folder)"
    for key in CACHE_PATH_KEYS:
        value = cache.get(key, "")
        if missing_absolute(value):
            return f"{key} {value} is missing"
    for system_file in sorted(build_dir.glob(SYSTEM_FILE_GLOB)):
        for included in INCLUDE_RE.findall(read_text(system_file)):
            if missing_absolute(included):
                return f"include {included} of {system_file.relative_to(build_dir)} is missing"
    for compiler_file in sorted(build_dir.glob(COMPILER_FILE_GLOB)):
        for variable, value in COMPILER_RE.findall(read_text(compiler_file)):
            if missing_absolute(value):
                return f"{variable} {value} of {compiler_file.relative_to(build_dir)} is missing"
    return None


def read_text(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return ""


def mtime(path: Path) -> float:
    try:
        return path.stat().st_mtime
    except OSError:
        return 0.0


def last_use(build_dir: Path, pseudo: bool = False) -> float:
    """The newest mtime of the folder and of its use markers, stat only (no walk): a rebuild or a test run counts.

    For the pseudo-entry the folder is `build/` itself, whose mtime moves with its other children, so it is left out.
    """
    stamps = [] if pseudo else [mtime(build_dir)]
    stamps += [mtime(build_dir / name) for name in USE_MARKERS]
    try:
        stamps += [mtime(child) for child in (build_dir / BIN_DIR).iterdir()]
    except OSError:
        pass
    return max(stamps)


def disk_usage(path: Path) -> int:
    """Disk usage in bytes of a tree, symlinks not followed and a hard-linked inode counted once."""
    seen: set[tuple[int, int]] = set()
    total = 0
    stack = [path]
    while stack:
        current = stack.pop()
        try:
            info = current.lstat()
        except OSError:
            continue
        if info.st_nlink > 1 and not current.is_dir():
            key = (info.st_dev, info.st_ino)
            if key in seen:
                continue
            seen.add(key)
        total += getattr(info, "st_blocks", 0) * BLOCK_BYTES or info.st_size
        if current.is_dir() and not current.is_symlink():
            try:
                stack += list(current.iterdir())
            except OSError:
                pass
    return total


def pseudo_size(build: Path) -> int:
    return sum(disk_usage(build / name) for name in PSEUDO_NAMES if (build / name).exists() or (build / name).is_symlink())


def build_leaves_checkout(checkout: Path) -> bool:
    """True when `<checkout>/build` is a symlink or resolves to a folder that is not directly in the checkout.

    Its children would then belong to another checkout (A/build -> B/build) and pass `guard` as A's.
    """
    build = checkout / BUILD_DIR
    return build.is_symlink() or build.resolve().parent != checkout.resolve()


def scan_checkout(checkout: Checkout) -> list[Entry]:
    """The build folders of one checkout, measured; nothing is judged here."""
    build = checkout.path / BUILD_DIR
    if not build.is_dir():
        return []
    if build_leaves_checkout(checkout.path):
        return [Entry(checkout, BUILD_DIR, build, TYPE_LINKED, 0, build.lstat().st_mtime, None)]
    entries: list[Entry] = []
    if (build / CACHE_FILE).is_file():
        entries.append(
            Entry(checkout, PSEUDO_NAME, build, TYPE_PSEUDO, pseudo_size(build), last_use(build, pseudo=True), stale_reason(build, checkout.path))
        )
    try:
        children = sorted(build.iterdir())
    except OSError:
        return entries
    for child in children:
        if not child.is_dir():
            continue
        if (child / CACHE_FILE).is_file():
            entries.append(Entry(checkout, child.name, child, TYPE_BUILD, disk_usage(child), last_use(child), stale_reason(child, checkout.path)))
        else:
            entries.append(Entry(checkout, child.name, child, TYPE_OTHER, disk_usage(child), last_use(child), None))
    return entries


def default_for(checkout: Checkout) -> str | None:
    try:
        return dev.default_preset(checkout.path, "desktop")
    except dev.DevError:
        return None


def classify(entry: Entry, now: float, days: int, default: str | None, busy: Busy) -> Verdict:
    """Stale first (whatever the age), then the default preset, a process in the folder, a session in the worker, recent."""
    if entry.type == TYPE_LINKED:
        return Verdict(KEEP, "build/ is a symlink or leaves the checkout")
    if entry.type == TYPE_OTHER:
        return Verdict(KEEP, "not a CMake build folder")
    if entry.stale:
        return Verdict(REMOVE, f"stale: {entry.stale}")
    if entry.type == TYPE_BUILD and entry.name == default:
        return Verdict(KEEP, "default preset")
    process = busy.uses(entry.path)
    if process:
        return Verdict(KEEP, f"in use by {describe(process)}")
    root = entry.checkout.session_root
    if root is not None:
        process = busy.session(root)
        if process:
            return Verdict(KEEP, f"session of {root.name}: {describe(process)}")
    age = age_days(entry, now)
    if age < days:
        return Verdict(KEEP, f"recent ({age} days)")
    return Verdict(REMOVE, f"unused {age} days")


def age_days(entry: Entry, now: float) -> int:
    return max(0, int((now - entry.last_use) // SECONDS_PER_DAY))


# --- removal ------------------------------------------------------------------------------------------------


class Refused(ValueError):
    """A path the sweeper will not delete."""


def guard(path: Path, checkout: Path) -> None:
    """Raise Refused unless `path` is a direct child of `<checkout>/build/`.

    The parent is resolved, the name is not: a symlink `build/<x>` is a legal target and is unlinked, never followed. A `build`
    that is (or contains) the checkout itself, or is a symlink out of the checkout, would make its children those of another
    checkout, so it is refused as well.
    """
    if path.name in ("", ".", "..") or ".." in path.parts:
        raise Refused(f"{path} is not a plain name")
    build = (checkout / BUILD_DIR).resolve()
    if checkout.resolve().is_relative_to(build):
        raise Refused(f"{build} is the checkout or holds it")
    if build_leaves_checkout(checkout):
        raise Refused(f"{checkout / BUILD_DIR} is a symlink or leaves the checkout")
    if path.parent.resolve() != build:
        raise Refused(f"{path} is not a direct child of {build}")


def make_writable(path: Path) -> None:
    """Give the owner write (and for folders read and search) access to a tree, so a read-only file can be deleted."""
    stack = [path]
    while stack:
        current = stack.pop()
        try:
            if current.is_symlink():
                continue
            mode = current.stat().st_mode
            if current.is_dir():
                current.chmod(mode | stat.S_IRWXU)
                stack += list(current.iterdir())
            else:
                current.chmod(mode | stat.S_IWUSR)
        except OSError:
            pass


def remove_tree(path: Path) -> str | None:
    """Delete a folder, a file or a symlink (the link only); one retry after clearing read-only bits. None, or the error."""
    for attempt in range(2):
        try:
            if path.is_symlink() or not path.is_dir():
                path.unlink()
            else:
                shutil.rmtree(path)
            return None
        except OSError as error:
            if not os.path.lexists(path):
                return None
            if attempt == 0 and isinstance(error, PermissionError):
                make_writable(path)
                continue
            return str(error)
    return None


def removal_targets(entry: Entry) -> list[Path]:
    """The pseudo-entry `.` is `build/` itself: only the fixed CMake names go, never the other children."""
    if entry.type != TYPE_PSEUDO:
        return [entry.path]
    return [entry.path / name for name in PSEUDO_NAMES if os.path.lexists(entry.path / name)]


def remove_entry(entry: Entry) -> str | None:
    """Delete one judged entry; None, or why it stayed."""
    checkout = entry.checkout.path
    try:
        targets = removal_targets(entry)
        for target in targets:
            guard(target, checkout)
    except Refused as error:
        return f"refused: {error}"
    errors = [error for error in (remove_tree(target) for target in targets) if error]
    return "; ".join(errors) if errors else None


def apply_plans(plans: list[Plan], now: float, days: int, busy: Busy) -> None:
    """Judge again with a fresh process table and a fresh last use, then remove what is still `remove`.

    `busy` is read by the caller right before this call: a build or a session that started since the scan keeps its folder.
    """
    for plan in plans:
        for item in plan.items:
            entry = item.entry
            entry.last_use = max(entry.last_use, last_use(entry.path, pseudo=entry.type == TYPE_PSEUDO))
            item.verdict = classify(entry, now, days, plan.default, busy)
            if item.verdict.action != REMOVE:
                continue
            error = remove_entry(entry)
            item.result = RESULT_REMOVED if error is None else f"{RESULT_FAILED}: {error}"


@dataclass
class Prune:
    main: Path
    ok: bool
    output: str


def prune_worktrees(checkouts: list[Checkout], apply: bool) -> list[Prune]:
    """`git worktree prune` for each main checkout (its `.git` is a folder): drops only registrations whose folder is gone.

    A worktree folder itself is never removed here; `tools/todo/worker.py` does that.
    """
    command = ["worktree", "prune", "-v"] + ([] if apply else ["--dry-run"])
    prunes = []
    for checkout in checkouts:
        if checkout.kind != KIND_MAIN or not (checkout.path / ".git").is_dir():
            continue
        try:
            result = subprocess.run(
                ["git", "-C", str(checkout.path), *command], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=GIT_TIMEOUT_SECONDS
            )
        except (OSError, subprocess.SubprocessError) as error:
            prunes.append(Prune(checkout.path, False, str(error)))
            continue
        prunes.append(Prune(checkout.path, result.returncode == 0, (result.stdout + result.stderr).strip()))
    return prunes


# --- the report ---------------------------------------------------------------------------------------------


def read_only_sizes(alltests_dir: Path) -> list[dict]:
    """Folders of the CI daemon and the caches: owned by their own tools, so only their size is shown."""
    home = Path.home()
    folders: list[Path] = []
    for parent in (home / CI_HOME, alltests_dir):
        try:
            folders += sorted(parent.iterdir())
        except OSError:
            pass
    folders.append(home / WEB_DEPLOY_CACHE)
    return [{"path": str(folder), "size": disk_usage(folder)} for folder in folders if folder.exists()]


def plan_checkouts(checkouts: list[Checkout], now: float, days: int, busy: Busy) -> list[Plan]:
    plans = []
    for checkout in checkouts:
        entries = scan_checkout(checkout)
        if entries:
            default = default_for(checkout)
            plans.append(Plan(checkout, default, [Item(entry, classify(entry, now, days, default, busy)) for entry in entries]))
    return plans


def build_report(plans: list[Plan], prunes: list[Prune], alltests_dir: Path, now: float, days: int, apply: bool) -> dict:
    items = [item for plan in plans for item in plan.items]
    removable = [item for item in items if item.verdict.action == REMOVE]
    freed = [item for item in removable if item.result == RESULT_REMOVED]
    report = {
        "mode": "apply" if apply else "dry-run",
        "days": days,
        "checkouts": [
            {
                "kind": plan.checkout.kind,
                "path": str(plan.checkout.path),
                "default_preset": plan.default,
                "folders": [
                    {
                        "name": item.entry.name,
                        "path": str(item.entry.path),
                        "type": item.entry.type,
                        "size": item.entry.size,
                        "last_use": item.entry.last_use,
                        "age_days": age_days(item.entry, now),
                        "action": item.verdict.action,
                        "reason": item.verdict.reason,
                        "result": item.result,
                    }
                    for item in plan.items
                ],
            }
            for plan in plans
        ],
        "would_free": sum(item.entry.size for item in removable),
        "would_free_folders": len(removable),
        "worktrees": [{"path": str(prune.main), "ok": prune.ok, "output": prune.output} for prune in prunes],
        "read_only": read_only_sizes(alltests_dir),
    }
    if apply:
        report["freed"] = sum(item.entry.size for item in freed)
        report["freed_folders"] = len(freed)
        report["failed"] = len(removable) - len(freed)
    return report


def human(size: int) -> str:
    value = float(size)
    for unit in ("B", "KB", "MB"):
        if value < 1024:
            return f"{value:.0f} {unit}" if unit == "B" else f"{value:.1f} {unit}"
        value /= 1024
    return f"{value:.1f} GB" if value < 1024 else f"{value / 1024:.1f} TB"


def tilde(path: str) -> str:
    home = str(Path.home())
    return "~" + path[len(home):] if path.startswith(home + os.sep) else path


def format_report(report: dict) -> str:
    lines: list[str] = []
    for checkout in report["checkouts"]:
        default = checkout["default_preset"]
        lines.append(f"{checkout['kind']}: {tilde(checkout['path'])}" + (f" (default preset {default})" if default else ""))
        width = max(len(folder["name"]) for folder in checkout["folders"])
        for folder in checkout["folders"]:
            result = f"  => {folder['result']}" if folder["result"] else ""
            lines.append(
                f"  {folder['name']:<{width}}  {human(folder['size']):>9}  {folder['age_days']:>4} d  {folder['action']}: {folder['reason']}{result}"
            )
    pruned = [prune for prune in report["worktrees"] if prune["output"]]
    if pruned:
        lines.append("git worktree prune:")
        for prune in pruned:
            lines.append(f"  {tilde(prune['path'])}")
            lines += [f"    {line}" for line in prune["output"].splitlines()]
    if report["mode"] == "apply":
        lines.append(f"freed {human(report['freed'])} in {report['freed_folders']} folders")
        if report["failed"]:
            lines.append(f"not removed: {report['failed']} folders")
    else:
        lines.append(f"would free {human(report['would_free'])} in {report['would_free_folders']} folders")
    if report["read_only"]:
        lines.append("not touched (size only):")
        lines += [f"  {tilde(item['path'])}  {human(item['size'])}" for item in report["read_only"]]
    return "\n".join(lines)


# --- the command line ---------------------------------------------------------------------------------------


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Report (and, with --apply, remove) old and stale build/<preset> folders.")
    parser.add_argument("--scan", action="append", type=Path, metavar="DIR", help="a parent folder of checkouts (default: the parent of the main checkout of this engine)")
    parser.add_argument("--days", type=int, default=DEFAULT_DAYS, help="a folder unused for this many days is removable (default %(default)s)")
    parser.add_argument("--apply", action="store_true", help="remove what the dry run marks `remove`")
    parser.add_argument("--dry-run", action="store_true", help="report only; this is the default")
    parser.add_argument("--json", action="store_true", help="print the report as JSON")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    if args.apply and args.dry_run:
        print("refused: --apply and --dry-run exclude each other", file=sys.stderr)
        return EXIT_REFUSED
    if args.days < 0:
        print("refused: --days must not be negative", file=sys.stderr)
        return EXIT_REFUSED
    scan_parents = [path.expanduser() for path in args.scan] if args.scan else [default_scan_parent()]
    alltests_dir = alltests_home()
    checkouts = find_checkouts(scan_parents, alltests_dir)
    now = time.time()
    plans = plan_checkouts(checkouts, now, args.days, Busy(read_processes()))
    if args.apply:
        apply_plans(plans, now, args.days, Busy(read_processes()))
    prunes = prune_worktrees(checkouts, args.apply)
    report = build_report(plans, prunes, alltests_dir, now, args.days, args.apply)
    print(json.dumps(report, indent=2) if args.json else format_report(report))
    if args.apply and report["failed"]:
        return EXIT_REFUSED
    return EXIT_OK if all(prune.ok for prune in prunes) else EXIT_ERROR


if __name__ == "__main__":
    sys.exit(main())
