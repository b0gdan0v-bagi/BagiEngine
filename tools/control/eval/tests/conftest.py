import sys
from pathlib import Path

EVAL_DIR = Path(__file__).resolve().parent.parent
CONTROL_DIR = EVAL_DIR.parent

# The modules under test import `scenario` and `bagi_control_client`; the doubles live with the control tests.
for folder in (CONTROL_DIR / "tests", CONTROL_DIR, EVAL_DIR):
    sys.path.insert(0, str(folder))
