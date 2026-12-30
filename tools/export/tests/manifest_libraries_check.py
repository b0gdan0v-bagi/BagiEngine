#!/usr/bin/env python3
"""ctest `BagiExportLibraries`: every desktop export manifest of the build names each library SDL_image loads by name.

Exit codes: 0 ok, 1 a manifest lacks a library, 77 no desktop manifest.
"""
import argparse
import json
import re
import sys
from pathlib import Path

SKIPPED = 77
LOADED_NAME = re.compile(r'^LOAD_[A-Z0-9_]+_DYNAMIC="?([^"]+)"?$')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifests", type=Path, required=True, help="the export/ folder of the build")
    parser.add_argument("--definitions", nargs="*", default=[], help="COMPILE_DEFINITIONS of SDL3_image")
    args = parser.parse_args()
    loaded = [match.group(1) for match in map(LOADED_NAME.match, args.definitions) if match]

    checked = 0
    failed = False
    for path in sorted(args.manifests.glob("*.json")):
        manifest = json.loads(path.read_text(encoding="utf-8"))
        if "libraries" not in manifest:  # a web manifest
            continue
        checked += 1
        missing = set(loaded) - {library["name"] for library in manifest["libraries"]}
        if missing:
            failed = True
            print(f"{path.name} lacks {', '.join(sorted(missing))}, which SDL_image loads by name")
    if not checked:
        print(f"no desktop export manifest in {args.manifests}")
        return SKIPPED
    if not failed:
        print(f"{checked} manifests name {', '.join(loaded) or 'nothing SDL_image loads by name'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
