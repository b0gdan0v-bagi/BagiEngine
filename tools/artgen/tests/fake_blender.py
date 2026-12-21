"""A stand-in for Blender in the tests of the CI's model runs: one program that answers for the scripts of the art pipeline
(model3d/blender_*.py) by the name after `--python`. `install` writes the program; the program itself runs `play`."""

import json
import shutil
import sys
from pathlib import Path

TESTS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(TESTS_DIR.parent))

from artgen_generators import tiny_png  # noqa: E402

BOUNDS = {"min": [0.0, 0.0, 0.0], "max": [1.0, 1.0, 1.0], "size": [1.0, 1.0, 1.0]}
SCENE_BYTES = b"a scene"


class FakeBlender:
    def __init__(self, program, log):
        self.program = program
        self.log = log

    def runs(self):
        """(script name, file names it was given) of every start."""
        if not self.log.is_file():
            return []
        return [tuple(json.loads(line)) for line in self.log.read_text(encoding="utf-8").splitlines()]


def install(folder, bad_clean=(), bad_views=(), scene_error=None):
    """A program in `folder`. `bad_clean` and `bad_views` are stems of models whose cleanup or picture fails; `scene_error` is why
    the scene cannot be made."""
    from test_artgen_model import stand_in  # the program runs this module too, and needs none of the tests'

    folder.mkdir(parents=True)
    log = folder / "runs.jsonl"
    config = {"log": str(log), "bad_clean": list(bad_clean), "bad_views": list(bad_views), "scene_error": scene_error}
    body = f"sys.path.insert(0, {str(TESTS_DIR)!r})\nimport fake_blender\nfake_blender.play(sys.argv[1:], {config!r})"
    return FakeBlender(str(stand_in(folder, body)), log)


def _say(prefix, **report):
    print(prefix + " " + json.dumps(report), flush=True)


def _note(config, script, files):
    with open(config["log"], "a", encoding="utf-8") as log:
        log.write(json.dumps([script, [Path(file).name for file in files]]) + "\n")


def _clean(config, arguments):
    source, target = Path(arguments["--input"]), Path(arguments["--output"])
    _note(config, "blender_clean.py", [source])
    if source.name.split(".")[0] in config["bad_clean"]:
        _say("ARTGEN_CLEAN", ok=False, error="holds no mesh")
        sys.exit(1)
    shutil.copyfile(source, target)
    _say("ARTGEN_CLEAN", ok=True, triangles={"before": 4, "after": 4})


def _views(config, job):
    _note(config, "blender_views.py", [model["source"] for model in job["models"]])
    for index, model in enumerate(job["models"]):
        _say("ARTGEN_VIEW", event="start", index=index)
        if Path(model["source"]).stem in config["bad_views"]:
            _say("ARTGEN_VIEW", event="done", index=index, ok=False, error="holds no mesh")
            continue
        Path(model["picture"]).write_bytes(tiny_png(8, 8, (index % 256, 0, 0)))
        _say("ARTGEN_VIEW", event="done", index=index, ok=True, triangles=4, bounds=BOUNDS)


def _scene(config, job):
    _note(config, "blender_scene.py", [model["file"] for model in job["models"]])
    if config["scene_error"]:
        _say("ARTGEN_SCENE", ok=False, error=config["scene_error"])
        sys.exit(1)
    for index in range(len(job["models"])):
        _say("ARTGEN_SCENE_MODEL", index=index, ok=True)
    Path(job["out"]).write_bytes(SCENE_BYTES)
    _say("ARTGEN_SCENE", ok=True, placed=len(job["models"]), failed=0)


def play(argv, config):
    script = Path(argv[argv.index("--python") + 1]).name
    rest = argv[argv.index("--") + 1:]
    arguments = dict(zip(rest[::2], rest[1::2]))
    if script == "blender_clean.py":
        _clean(config, arguments)
        return
    job = json.loads(Path(arguments["--job"]).read_text(encoding="utf-8"))
    {"blender_views.py": _views, "blender_scene.py": _scene}[script](config, job)
