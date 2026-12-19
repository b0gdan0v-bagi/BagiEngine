#!/usr/bin/env python3
"""Asks a game executable for the engine's verdict on every `.glb` of its content roots.

A game loads a model only when a scene names it, so without this a file the importer refuses is found at play time. The
verdict is `<exe> --check-model=<file>` (src/Modules/BECore/Model/CLAUDE.md), one process per file.

    python3 CI/scripts/check_models.py --exe <exe> --root . --root tools/demo          (the engine)
    python3 engine/CI/scripts/check_models.py --exe <exe> --root engine --root .       (a game)

Every `.glb` under `<root>/assets/` is checked. Exit code 0 when every file was read (warnings are printed and never fail,
and a root with no model is fine), 1 when a file was refused or got no verdict, 77 when the executable does not exist.
Standard library only.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "artgen"))

import artgen_model  # noqa: E402

CONTENT_FOLDER = "assets"
EXIT_OK, EXIT_FAILED, EXIT_NO_PROGRAM = 0, 1, 77


def models_of(roots: list[str]) -> list[Path]:
    """The model files under the content folder of each root; a file reached twice is listed once."""
    found: dict[Path, Path] = {}
    for root in roots:
        for path in sorted((Path(root) / CONTENT_FOLDER).rglob("*")):
            if path.suffix.lower() == artgen_model.MODEL_SUFFIX and path.is_file():
                found.setdefault(path.resolve(), path)
    return list(found.values())


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", required=True, help="the game executable that judges the files")
    parser.add_argument("--root", action="append", required=True, help="a content root; repeat for each one")
    args = parser.parse_args(argv)
    # A path or a sentence of the importer may hold what a cp1252 console cannot encode
    sys.stdout.reconfigure(errors="replace")

    # Resolved, so that a bare name is never looked up on PATH
    program = Path(args.exe).resolve()
    if not program.is_file():
        print(f"{program}: no such executable, nothing is checked")
        return EXIT_NO_PROGRAM

    files = models_of(args.root)
    failures = warnings = 0
    for path in files:
        verdict = artgen_model.check_model(program, path)
        if not verdict["passed"]:
            failures += 1
            print(f"{path}: {verdict['error']}")
            continue
        for warning in verdict["metrics"].get("warnings", []):
            warnings += 1
            print(f"warning: {path}: {warning}")
    print(f"models: {len(files)}, failures: {failures}, warnings: {warnings}")
    return EXIT_FAILED if failures else EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
