#!/usr/bin/env python3
"""Reads and changes a calculation sheet through the control API: what docs/guide/calculation-sheet.md shows, run by ctest as BagiDemoGuideScript.calculation_sheet.

    python3 docs/guide/scripts/calculation_sheet.py [path of BagiDemo] [--cleanup]

It starts BagiDemo headless in the editor over a copy of docs/guide/examples/calculation-sheet/ (the content overlay: every save lands there, never in the
repository), reads the sheet, makes a unit mistake, takes it back and raises the load. The folder it makes is removed by --cleanup (what ctest passes to every
script) after a pass, so a failed run leaves it to look at.

Exit code: 0 every claim held, 1 one did not (an assert), 77 the app is not built (ctest reads it as skipped).
Standard library only; Python 3.10 or later.
"""

import shutil
import sys
import tempfile
from pathlib import Path

ENGINE_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "control"))

from bagi_control_client import ControlError  # noqa: E402
from bagi_session import AppSession  # noqa: E402

DEFAULT_APP = "build/macos-debug/bin/BagiDemo"
EXIT_SKIPPED = 77
CLEANUP_FLAG = "--cleanup"
EXAMPLE = ENGINE_ROOT / "docs" / "guide" / "examples" / "calculation-sheet"
SHEET_FILE = "config/Screw.xml"
SHEET = "config:Screw"


def rows_of(session: AppSession) -> dict:
    answer = session.call("sheet_read", {"sheet": "Screw"})
    assert answer["ok"], answer
    return {row["name"]: row for row in answer["rows"]}


def read_the_sheet(session: AppSession) -> None:
    listed = session.call("sheet_read")["sheets"]
    print("sheets:", listed)
    assert {"brokenLimits": 0, "errors": 0, "name": "Screw", "ok": True, "rows": 6} in listed

    torque = rows_of(session)["torque"]
    print("torque:", torque["value"], torque["unit"], torque["max"])
    assert abs(torque["value"] - 1.1426) < 0.0001 and torque["max"]["ok"]


def make_a_unit_mistake(session: AppSession) -> None:
    session.call("doc_open", {"path": SHEET_FILE})
    session.call("doc_set", {"document": SHEET, "path": "formulas[0].unit", "value": "N"})
    try:
        session.call("doc_save", {"document": SHEET})
    except ControlError as error:
        print("refused:", error)
        assert "torque" in str(error)
    else:
        raise AssertionError("a force times a length was saved as N")
    session.call("doc_set", {"document": SHEET, "path": "formulas[0].unit", "value": "N*m"})


def raise_the_load(session: AppSession) -> None:
    session.call("doc_set", {"document": SHEET, "path": "inputs[0].value", "value": 12})
    session.call("doc_save", {"document": SHEET})

    torque = rows_of(session)["torque"]
    print("torque:", torque["value"], torque["unit"], torque["max"])
    assert abs(torque["value"] - 13.712) < 0.001
    assert not torque["max"]["ok"] and torque["max"]["margin"] < 0


def main() -> int:
    arguments = [argument for argument in sys.argv[1:] if argument != CLEANUP_FLAG]
    exe = Path(arguments[0] if arguments else ENGINE_ROOT / DEFAULT_APP)
    if not exe.is_file():
        print(f"skipped: no app at {exe.name}")
        return EXIT_SKIPPED

    folder = Path(tempfile.mkdtemp(prefix="bagi-sheet-"))
    session = AppSession()
    try:
        shutil.copytree(EXAMPLE / "config", folder / "config")
        session.launch(exe=str(exe), editor=True, content_overlay=str(folder))
        read_the_sheet(session)
        make_a_unit_mistake(session)
        raise_the_load(session)
    finally:
        session.close()
        if CLEANUP_FLAG in sys.argv[1:]:
            shutil.rmtree(folder, ignore_errors=True)
        else:
            print("kept:", folder)
    return 0


if __name__ == "__main__":
    sys.exit(main())
