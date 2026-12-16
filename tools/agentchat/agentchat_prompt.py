"""The system prompt of the agent: the loader and the file are tools/control/bagi_native_prompt.py's, re-exported so the backends read it from here."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

from bagi_native_prompt import PROMPT_FILE, load  # noqa: E402,F401
