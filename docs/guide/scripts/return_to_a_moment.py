#!/usr/bin/env python3
"""Saves a moment of BagiDemo and returns to it: what docs/guide/control-api.md shows, run by ctest as BagiDemoGuideScript.return_to_a_moment.

    python3 docs/guide/scripts/return_to_a_moment.py [path of BagiDemo]

Exit code: 0 every claim held, 1 one did not (an assert), 77 the app is not built (ctest reads it as skipped).
Standard library only; Python 3.10 or later.
"""

import sys
import tempfile
from pathlib import Path

ENGINE_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "control"))

from bagi_control_client import ControlError  # noqa: E402
from bagi_session import AppSession  # noqa: E402

DEFAULT_APP = "build/macos-debug/bin/BagiDemo"
EXIT_SKIPPED = 77
FRAME_SECONDS = 1 / 60
TITLE = {"node": "Text/Title", "component": "TextComponent", "path": "text"}


def main() -> int:
    paths = [argument for argument in sys.argv[1:] if argument != "--cleanup"]
    exe = Path(paths[0] if paths else ENGINE_ROOT / DEFAULT_APP)
    if not exe.is_file():
        print(f"skipped: no app at {exe.name}")
        return EXIT_SKIPPED

    session = AppSession()
    try:
        session.launch(exe=str(exe), extra=["--catalog"])
        with tempfile.TemporaryDirectory() as folder:
            session.step(30, FRAME_SECONDS)
            moment = str(Path(folder) / "moment.state.xml")
            title = session.call("scene_get", TITLE)["value"]
            saved = session.call("state_dump", {"path": moment})
            frame = session.call("status")["frame"]
            for row in saved["unsaved"]:
                print(f"not saved: {row['what']} ({row['why']})")
            assert "held input" in [row["what"] for row in saved["unsaved"]]

            session.call("scene_set", {**TITLE, "value": "Changed"})
            session.step(30, FRAME_SECONDS)
            session.call("state_load", {"path": moment})
            assert session.call("scene_get", TITLE)["value"] == title
            assert session.call("status")["frame"] == frame

            try:
                session.call("state_load", {"path": str(Path(folder) / "other.state.xml")})
                raise AssertionError("a file that is not there was loaded")
            except ControlError as error:
                print("refused:", error.code)
                assert error.code == "dump_failed"

        session.quit()  # the app's stdout is block-buffered: a Warning is in its log for sure only after it has exited
        problems = session.log_problems()
        print("log problems:", problems)
        assert problems == []
    finally:
        session.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
