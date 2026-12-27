#!/usr/bin/env python3
"""Lists the processes stuck in the kernel on macOS: state `U` (uninterruptible) and `E` (exiting) in `ps`.

    python3 CI/scripts/stuck_processes.py [--under <dir>] [--json]

Such a process ignores `kill -9`, holds its memory and only a reboot clears it (`.claude/rules/build-project.md`, "Gotchas"); a
`ctest` that waits on a shard in this state never ends, so `run_ctest.py` runs this scan after it gave up. `--under` keeps the
processes whose command names a path under <dir> or whose working folder is under it (a process started from a build folder shows a
relative `build/<preset>/bin/...` command, so the working folder decides there). One line per process (pid, age, command) and a
final count; `--json` prints the records instead.

Exit code 0 when none, 1 when some, 2 when `ps` cannot be read, 77 off macOS. Standard library only.
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Callable, Iterable, List, Optional

EXIT_NONE, EXIT_STUCK, EXIT_ERROR, EXIT_NOT_MAC = 0, 1, 2, 77
PS_COMMAND = ["ps", "-axo", "pid,ppid,stat,etime,command"]
# A hung process can make a query about itself hang too
QUERY_TIMEOUT_SECONDS = 15
SECONDS_PER_UNIT = (1, 60, 3600)
SECONDS_PER_DAY = 24 * 3600


@dataclass(frozen=True)
class Stuck:
    pid: int
    ppid: int
    stat: str
    age_seconds: int
    command: str


def age_of(etime: str) -> int:
    """Seconds of a `ps` elapsed time `[[dd-]hh:]mm:ss`."""
    days, _, clock = etime.rpartition("-")
    parts = [int(part) for part in clock.split(":")]
    seconds = sum(value * unit for value, unit in zip(reversed(parts), SECONDS_PER_UNIT))
    return seconds + (int(days) * SECONDS_PER_DAY if days else 0)


def parse_ps(text: str) -> List[Stuck]:
    """The processes of a `ps -axo pid,ppid,stat,etime,command` text whose state holds both `U` and `E`."""
    found = []
    for line in text.splitlines():
        fields = line.split(None, 4)
        if len(fields) < 5 or not fields[0].isdigit():
            continue
        pid, ppid, stat, etime, command = fields
        if "U" in stat and "E" in stat:
            found.append(Stuck(int(pid), int(ppid), stat, age_of(etime), command))
    return found


def is_under(path: str, folder: str) -> bool:
    return path == folder or path.startswith(folder.rstrip("/") + "/")


def command_is_under(command: str, folder: str) -> bool:
    # The command is the whole line, so the path may hold spaces: look for the folder at the start or after a space or `=`
    marker = folder.rstrip("/") + "/"
    return command.startswith(marker) or any(sep + marker in command for sep in (" ", "="))


def filter_under(stuck: Iterable[Stuck], folder: str, working_folders: Callable[[List[int]], dict]) -> List[Stuck]:
    """The processes whose command or working folder is under `folder`; `working_folders` maps pids to folders."""
    stuck = list(stuck)
    unsure = [item.pid for item in stuck if not command_is_under(item.command, folder)]
    folders = working_folders(unsure) if unsure else {}
    unanswered = [pid for pid in unsure if pid not in folders]
    if unanswered:
        print(f"stuck_processes: no working folder known for pid(s) {', '.join(map(str, unanswered))}: left out of --under",
              file=sys.stderr)
    return [item for item in stuck
            if command_is_under(item.command, folder) or is_under(folders.get(item.pid, ""), folder)]


def read_working_folders(pids: List[int]) -> dict:
    """pid -> working folder through lsof; a pid lsof does not answer for is left out."""
    try:
        result = subprocess.run(["lsof", "-a", "-d", "cwd", "-Fpn", "-p", ",".join(map(str, pids))],
                                capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=QUERY_TIMEOUT_SECONDS)
    except (OSError, subprocess.TimeoutExpired):
        return {}
    folders, pid = {}, None
    for line in result.stdout.splitlines():
        if line.startswith("p") and line[1:].isdigit():
            pid = int(line[1:])
        elif line.startswith("n") and pid is not None:
            folders[pid] = line[1:]
    return folders


def scan(under: Optional[str] = None) -> List[Stuck]:
    """The stuck processes of this machine now; raises OSError or subprocess.TimeoutExpired when `ps` cannot be read."""
    text = subprocess.run(PS_COMMAND, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=QUERY_TIMEOUT_SECONDS, check=True).stdout
    stuck = parse_ps(text)
    return filter_under(stuck, under, read_working_folders) if under else stuck


def age_text(seconds: int) -> str:
    days, rest = divmod(seconds, SECONDS_PER_DAY)
    return (f"{days}d " if days else "") + f"{rest // 3600:02d}:{rest % 3600 // 60:02d}:{rest % 60:02d}"


def line_of(item: Stuck) -> str:
    return f"{item.pid} {age_text(item.age_seconds)} {item.command}"


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--under", help="only the processes whose command or working folder is under this folder")
    parser.add_argument("--json", action="store_true", help="print the records as JSON")
    args = parser.parse_args(argv)

    if sys.platform != "darwin":
        print("stuck_processes: only macOS has this state, nothing to scan")
        return EXIT_NOT_MAC
    under = str(Path(args.under).resolve()) if args.under else None
    try:
        stuck = scan(under)
    except (OSError, subprocess.SubprocessError) as error:
        print(f"stuck_processes: ps failed: {error}", file=sys.stderr)
        return EXIT_ERROR
    if args.json:
        print(json.dumps([asdict(item) for item in stuck], indent=2))
    else:
        for item in stuck:
            print(line_of(item))
        print(f"{len(stuck)} stuck")
    return EXIT_STUCK if stuck else EXIT_NONE


if __name__ == "__main__":
    sys.exit(main())
