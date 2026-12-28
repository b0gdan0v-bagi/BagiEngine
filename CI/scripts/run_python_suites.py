#!/usr/bin/env python3
"""Runs the pytest suites of the engine that need a runner of their own: ctest has none of them (pipelines.toml, job windows-tests.tests).

    python CI/scripts/run_python_suites.py

Each suite is a `python -m pytest <suite> -q -rf` of its own from the repository root, so a red one neither stops nor hides the next;
the last lines give the result of each. The interpreter is the one of the root's .venv when there is one (a step of a pipeline has no
shell to activate it), else the one that runs this script. Exit code 0 when every suite is green, 1 otherwise: a missing suite folder and
a suite that collects no test are red too. Standard library only.
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

SUITES = ("tools/artgen/tests", "tools/common/tests", "tools/export/tests", "tools/mobile/tests", "CI/scripts/tests")


def interpreter(root: Path) -> str:
    for python in (root / ".venv" / "Scripts" / "python.exe", root / ".venv" / "bin" / "python"):
        if python.is_file():
            return str(python)
    return sys.executable


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2], help="the repository root")
    root = parser.parse_args().root.resolve()

    python = interpreter(root)
    codes = {}
    for suite in SUITES:
        print(f"== {suite}", flush=True)
        codes[suite] = subprocess.run([python, "-m", "pytest", suite, "-q", "-rf"], cwd=root, check=False).returncode
    for suite, code in codes.items():
        print(f"{suite}: {'passed' if code == 0 else f'FAILED (pytest exit code {code})'}")
    return 1 if any(codes.values()) else 0


if __name__ == "__main__":
    sys.exit(main())
