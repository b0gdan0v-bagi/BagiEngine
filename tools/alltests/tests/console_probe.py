"""Asks alltests.pid_alive about processes from a console of its own and counts the Ctrl+C that arrive, for test_pid_alive.py (Windows).
Its argument is the pid of the test run; it prints one JSON object. It refuses a console that pid is in: the Ctrl+C it listens for,
and the one it sends to prove that it would hear one, reach every program of the console."""

import ctypes
import json
import os
import signal
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import alltests  # noqa: E402

EXIT_SHARED_CONSOLE = 42
NEVER_A_PID = 0xFFFFFFF0
SYSTEM_PID = 4  # alive, and never ours to open in full
CONSOLE_LIST_SIZE = 64
LISTEN_S = 1.0
CONTROL_LIMIT_S = 10.0
CHILD_LIMIT_S = 30.0
POLL_S = 0.05


def console_pids(kernel32) -> list[int]:
    """The processes attached to this console; empty when Windows does not say."""
    size = CONSOLE_LIST_SIZE
    while True:
        pids = (ctypes.c_uint32 * size)()
        count = kernel32.GetConsoleProcessList(pids, size)
        if count <= size:
            return list(pids[:count])
        size = count


def start_child(creationflags: int = 0) -> subprocess.Popen:
    """A process that lives until its stdin is closed."""
    return subprocess.Popen([sys.executable, "-c", "import sys; sys.stdin.read()"], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                            creationflags=creationflags)


def end_child(child: subprocess.Popen) -> None:
    child.stdin.close()
    child.wait(timeout=CHILD_LIMIT_S)


def ask(pid: int) -> bool | str:
    try:
        return alltests.pid_alive(pid)
    except Exception as error:
        return type(error).__name__


def listen(heard: list, limit: float, until_heard: bool = False) -> None:
    end = time.monotonic() + limit
    while time.monotonic() < end and not (until_heard and heard):
        time.sleep(POLL_S)


def main() -> int:
    kernel32 = ctypes.WinDLL("kernel32")
    attached = console_pids(kernel32)
    if not attached or int(sys.argv[1]) in attached:
        print(f"the console is not the probe's own: {attached}", file=sys.stderr)
        return EXIT_SHARED_CONSOLE

    # A parent may have handed down "ignore Ctrl+C", with which nothing would ever be heard
    kernel32.SetConsoleCtrlHandler(None, False)
    heard = []
    signal.signal(signal.SIGINT, lambda number, frame: heard.append(number))

    answers = {"own": ask(os.getpid())}
    # The order matters: asked right after a pid of this console, a question by signal 0 delivers a Ctrl+C
    answers["system"] = ask(SYSTEM_PID)
    live = start_child()
    answers["live child"] = ask(live.pid)
    # What a lock usually names: a run started from another console
    outsider = start_child(subprocess.CREATE_NO_WINDOW)
    answers["live, another console"] = ask(outsider.pid)
    ended = start_child()
    end_child(ended)
    ended_pid = ended.pid
    answers["ended child, handle open"] = ask(ended_pid)
    del ended
    answers["ended child, handle closed"] = ask(ended_pid)
    answers["never a pid"] = ask(NEVER_A_PID)

    listen(heard, LISTEN_S)
    from_questions = len(heard)

    end_child(live)
    end_child(outsider)
    heard.clear()
    kernel32.GenerateConsoleCtrlEvent(signal.CTRL_C_EVENT, 0)
    listen(heard, CONTROL_LIMIT_S, until_heard=True)

    print(json.dumps({"answers": answers, "ctrl_c_from_questions": from_questions, "control_heard": bool(heard)}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
