"""alltests.pid_alive on Windows. It is asked only by console_probe.py, in a hidden console of its own: a wrong way of asking sends
Ctrl+C to every program of the console, which here would be the one that runs the tests."""

import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

pytestmark = pytest.mark.skipif(sys.platform != "win32", reason="the Windows way of asking about a process")

PROBE = Path(__file__).resolve().parent / "console_probe.py"
PROBE_LIMIT_S = 120


def test_pid_alive_answers_without_a_ctrl_c():
    # CREATE_NEW_PROCESS_GROUP alone would share the caller's console
    run = subprocess.run([sys.executable, str(PROBE), str(os.getpid())], creationflags=subprocess.CREATE_NO_WINDOW,
                         stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=PROBE_LIMIT_S)
    assert run.returncode == 0, run.stderr
    report = json.loads(run.stdout)
    assert report["ctrl_c_from_questions"] == 0, run.stderr
    assert report["answers"] == {
        "own": True,
        "live child": True,
        "live, another console": True,
        "ended child, handle open": False,
        "ended child, handle closed": False,
        "never a pid": False,
        "system": True,
    }, run.stderr
    assert report["control_heard"], run.stderr
