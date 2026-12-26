#!/usr/bin/env python3
"""
The job `pack` of the engine's `artgen` pipeline (tools/artgen/ci/CLAUDE.md, "The archive of the picks"): what the person marked
in this run, as one zip that any project brings in. Standard library only.

    python3 tools/artgen/ci_pack.py --run N [--out artgen/out/picked.zip] [--bagi-ci PROGRAM]

The zip holds `<name>.<suffix>` and `<name>.artgen.json` per pick, a marked picture of a 3D model as the model itself, from the
model store of this machine; without a mark it holds `none.txt`. Exit codes: 0 done, 1 the picks could not be taken.
"""

import argparse
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import artgen_ci  # noqa: E402
import artgen_ci_models  # noqa: E402
import artgen_picks  # noqa: E402
import artgen_service  # noqa: E402

EXIT_OK = 0
EXIT_FAILED = 1


def pack(run, out, command):
    """Writes the zip of the picks of the server's run `run` to `out`; the names of the packed files. A PicksError says why there
    is none."""
    with tempfile.TemporaryDirectory(prefix="artgen-picks-") as folder:
        into = Path(folder) / "picks"
        artgen_picks.fetch(run, into, command)
        # A run with no mark leaves nothing, which `find` would refuse as a folder without a pick
        picks = artgen_picks.find(into) if any(path.is_file() for path in into.rglob("*")) else []
        files = {}
        for pick, name in zip(picks, artgen_picks.derive_names(picks, set())):
            files[name + pick.path.suffix.lower()] = pick.path
            files[name + artgen_service.PROVENANCE_SUFFIX] = pick.provenance_path
        out.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
            for name, path in files.items():
                archive.write(path, name)
            if not files:
                archive.writestr(artgen_ci_models.NONE_FILE, "nothing was marked in this run\n")
    return list(files)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--run", type=int, required=True, help="the number of the run on the CI server")
    parser.add_argument("--out", default=artgen_ci.CI_PICKED, help=f"the zip (default {artgen_ci.CI_PICKED})")
    parser.add_argument("--bagi-ci", metavar="PROGRAM", help="the CI client (default bagi-ci on PATH)")
    args = parser.parse_args(argv)
    command = [args.bagi_ci] if args.bagi_ci else artgen_picks.BAGI_CI_COMMAND
    try:
        packed = pack(args.run, Path(args.out), command)
    except (artgen_picks.PicksError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_FAILED
    for name in packed:
        print(name)
    print(f"{len(packed)} files in {args.out}" if packed else f"nothing was marked: {args.out} holds {artgen_ci_models.NONE_FILE}")
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
