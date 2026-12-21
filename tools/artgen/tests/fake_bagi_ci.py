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

import artgen_blender  # noqa: E402
import artgen_store  # noqa: E402
import ci_generate  # noqa: E402
import fake_blender  # noqa: E402

EXIT_VARIABLE = "FAKE_BAGI_CI_EXIT"
SOURCE_VARIABLE = "FAKE_BAGI_CI_SOURCE"
LOG_VARIABLE = "FAKE_BAGI_CI_LOG"
LAYOUT = Path("generate") / "art"
MODEL_PRESET = {"preset": 1, "workflow": "trellis2_model", "prompt": "{subject}", "cleanup": {}}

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


def make_model_source(folder, monkeypatch, objects, count=1, seed=5):
    """Makes into `folder` the pictures of a model run over the fake generator and the stand-in Blender, the models being in the
    store of this test (`<store>/<folder>_game/12/`); `objects` is a list of `(name, subject)`. The models beside their provenance
    are in `<folder>-models`. Returns `folder`."""
    folder = Path(folder)
    game_root = folder.parent / f"{folder.name}_game"
    presets = game_root / "artgen" / "presets"
    presets.mkdir(parents=True)
    (presets / "toy.json").write_text(json.dumps(MODEL_PRESET), encoding="utf-8")
    blender = fake_blender.install(folder.parent / f"{folder.name}_blender")
    monkeypatch.setattr(artgen_blender, "find_blender", lambda explicit=None: explicit or blender.program)
    monkeypatch.setenv(artgen_store.RUN_ENV, "12")
    listed = folder.parent / f"{folder.name}_subjects.txt"
    listed.write_text("toys\n\nsubjects:\n" + "".join(f"- {name}: {text}\n" for name, text in objects), encoding="utf-8")
    code = ci_generate.main(["--game-root", str(game_root), "--preset", "toy", "--count", str(count), "--seed", str(seed),
                             "--subject-file", str(listed), "--out", str(folder), "--generator", "fake"], environ={})
    assert code == ci_generate.EXIT_OK
    return folder


def read_log(path):
    path = Path(path)
    return [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines()] if path.is_file() else []
