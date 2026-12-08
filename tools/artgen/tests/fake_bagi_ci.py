"""A stand-in for `bagi-ci picks <run> --into <folder>` and the picks it lays down, made by the real generation step over the fake
generator, so a test sees provenances as `tools/artgen` writes them.

The program is a Python file: `command(tmp_path)` is what `artgen_picks.fetch(command=...)` takes. It copies the tree named by
FAKE_BAGI_CI_SOURCE to `<into>/generate/art/` (the layout of `bagi-ci picks`), appends its arguments to FAKE_BAGI_CI_LOG and exits
with FAKE_BAGI_CI_EXIT (default 0)."""

import json
import shutil
import sys
from pathlib import Path

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import ci_generate  # noqa: E402

EXIT_VARIABLE = "FAKE_BAGI_CI_EXIT"
SOURCE_VARIABLE = "FAKE_BAGI_CI_SOURCE"
LOG_VARIABLE = "FAKE_BAGI_CI_LOG"
LAYOUT = Path("generate") / "art"

PROGRAM = f"""
import json, os, shutil, sys
from pathlib import Path

args = sys.argv[1:]
log = os.environ.get({LOG_VARIABLE!r})
if log:
    with open(log, "a", encoding="utf-8") as stream:
        stream.write(json.dumps(args) + "\\n")
source = os.environ.get({SOURCE_VARIABLE!r})
if source and args[:1] == ["picks"] and "--into" in args:
    target = Path(args[args.index("--into") + 1]) / {LAYOUT.as_posix()!r}
    shutil.copytree(source, target, dirs_exist_ok=True)
print("fake bagi-ci: picks", args[1])
sys.exit(int(os.environ.get({EXIT_VARIABLE!r}, "0")))
"""


def command(folder):
    """The fake program as `fetch`'s `command` argument."""
    program = Path(folder) / "fake_bagi_ci.py"
    program.write_text(PROGRAM, encoding="utf-8", newline="\n")
    return [sys.executable, str(program)]


def make_source(folder, runs, game_root=None):
    """Makes the files of the picks into `folder` by `ci_generate` on the fake generator; `runs` is a list of
    `(preset, subject, count, first seed)`. Returns `folder`."""
    folder = Path(folder)
    game_root = Path(game_root) if game_root else folder.parent / "source_game"
    for index, (preset, subject, count, seed) in enumerate(runs):
        out = folder.parent / f"{folder.name}_gen{index}"
        code = ci_generate.main(
            ["--game-root", str(game_root), "--preset", preset, "--count", str(count), "--seed", str(seed), "--out", str(out), "--generator", "fake"],
            environ={ci_generate.SUBJECT_ENV: subject},
        )
        assert code == ci_generate.EXIT_OK
        shutil.copytree(out, folder, dirs_exist_ok=True)
    return folder


def read_log(path):
    path = Path(path)
    return [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines()] if path.is_file() else []
