#!/usr/bin/env python3
"""Presses a bound key on the input example of docs/guide/input-actions.md, run by ctest as BagiDemoGuideScript.input_actions.

    python3 docs/guide/scripts/input_actions.py [path of BagiDemo]

Exit code: 0 every claim held, 1 one did not (an assert), 77 the app is not built (ctest reads it as skipped).
Standard library only; Python 3.10 or later.
"""

import shutil
import sys
import tempfile
from pathlib import Path

ENGINE_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "control"))

from bagi_session import AppSession  # noqa: E402

DEFAULT_APP = "build/macos-debug/bin/BagiDemo"
EXAMPLE = ENGINE_ROOT / "docs" / "guide" / "examples" / "input-actions"
EXIT_SKIPPED = 77
FRAME_SECONDS = 1 / 60


def main() -> int:
    exe = Path(sys.argv[1] if len(sys.argv) > 1 else ENGINE_ROOT / DEFAULT_APP)
    if not exe.is_file():
        print(f"skipped: no app at {exe.name}")
        return EXIT_SKIPPED

    with tempfile.TemporaryDirectory() as folder:
        overlay = Path(folder) / "bagi-input"
        shutil.copytree(EXAMPLE, overlay)
        drive(exe, overlay)
    return 0


def drive(exe: Path, overlay: Path) -> None:
    session = AppSession()
    try:
        session.launch(exe=str(exe), extra=["--catalog"], content_overlay=str(overlay))
        session.step(5, FRAME_SECONDS)
        quiet, _ = session.screenshot()

        held = session.call("key_down", {"key": "Space"})
        print("held:", held["actions"])
        assert held["actions"] == [{"down": True, "name": "Pop"}]
        released = session.call("key_up", {"key": "Space"})
        print("released:", released["actions"])
        assert released["actions"] == [{"down": False, "name": "Pop"}]

        session.step(40, FRAME_SECONDS)
        burst, _ = session.screenshot()
        assert burst != quiet, "the press of Space sent no Pop: the picture did not change"

        session.quit()  # the app's stdout is block-buffered: a Warning is in its log for sure only after it has exited
        problems = session.log_problems()
        print("log problems:", problems)
        assert problems == []
    finally:
        session.close()


if __name__ == "__main__":
    sys.exit(main())
