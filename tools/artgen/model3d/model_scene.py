"""
One `.blend` with every `.glb` of a folder on a grid, a row per object (tools/artgen/model3d/CLAUDE.md, "A scene of a batch").

    python3 tools/artgen/model3d/model_scene.py <folder> --out <file.blend> [--texture-size N] [--blender P]

This half runs on the system Python: it picks the files, decides every number of the layout and the view, writes them into a job
file and runs blender_scene.py of this folder in a headless Blender, which only builds what the job says. Standard library only.
"""

import argparse
import collections
import json
import math
import os
import re
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import artgen_blender  # noqa: E402
import artgen_model  # noqa: E402
import artgen_picks  # noqa: E402
import artgen_service  # noqa: E402

SCRIPT = Path(__file__).resolve().with_name("blender_scene.py")
# The lines the script prints (blender_scene.py): one per model, one at the end
MODEL_PREFIX = "ARTGEN_SCENE_MODEL "
REPORT_PREFIX = "ARTGEN_SCENE "
SCENE_SUFFIX = ".blend"
DEFAULT_TEXTURE_SIZE = 512
EXIT_FAILED = 1
EXIT_REFUSED = 2
# The time limit of a run: the start of Blender and the save, and a share for every model
TIME_LIMIT_BASE_S = 300.0
TIME_LIMIT_PER_MODEL_S = 30.0
# How much of Blender's output an error sentence keeps
TAIL_LINES = 20

# The layout, in Blender units: the floor is XY, the viewer looks toward +Y, a cell holds a model with its label in front of it.
# The longest side of a model's bounding box
MODEL_SIZE = 1.0
COLUMN_STEP = 1.5
# Wide enough for a tall model of the row in front not to hide a label, seen at the elevation of the view
ROW_STEP = 2.4
# Where a model's centre and its label are from the centre of their cell, along Y
MODEL_OFFSET_Y = 0.2
LABEL_OFFSET_Y = -0.55
LABEL_SIZE = 0.18
LABEL_WIDTH = 0.9 * COLUMN_STEP
# The advance of a character of Blender's font as a share of the text size, rounded up
LABEL_CHARACTER_WIDTH = 0.6

# The view the file opens with: from the front and above. The lens and sensor are those of a viewport, the aspect is that of the
# 3D view of a wide screen (height over width).
VIEW_ELEVATION_DEG = 40.0
VIEW_LENS_MM = 50.0
VIEW_SENSOR_MM = 72.0
VIEW_ASPECT = 9.0 / 16.0
VIEW_MARGIN = 1.05
VIEW_CLIP_END_MIN = 1000.0


class Refused(Exception):
    """What stops a run before Blender starts; the sentence says what to change."""


def select_models(folder):
    """Every `.glb` under `folder` at any depth, the suffix compared without case, the raw files of a cleanup left out; by path."""
    root = Path(folder)
    files = (path for path in root.rglob("*")
             if path.is_file() and path.suffix.lower() == artgen_model.MODEL_SUFFIX and not artgen_picks.is_raw(path))
    return sorted(files, key=lambda path: path.relative_to(root).as_posix())


def object_name(path):
    """The object a variant belongs to: the `name` of its provenance, else its stem without a trailing `_<seed>`."""
    path = Path(path)
    try:
        provenance = json.loads(path.with_name(path.stem + artgen_service.PROVENANCE_SUFFIX).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        provenance = None
    name = provenance.get("name") if isinstance(provenance, dict) else None
    if isinstance(name, str) and name:
        return name
    return re.sub(r"_\d+$", "", path.stem) or path.stem


def natural_key(text):
    """Orders the digit runs of a name as numbers, so that seed 999 comes before 1000."""
    parts = re.split(r"(\d+)", text)
    return [int(part) if index % 2 else part.casefold() for index, part in enumerate(parts)], text


def group_rows(paths):
    """`[(object name, [path, ...])]`: the rows by name, the variants of a row by their stems."""
    rows = {}
    for path in paths:
        rows.setdefault(object_name(path), []).append(path)
    return [(name, sorted(rows[name], key=lambda path: (natural_key(path.stem), path.as_posix())))
            for name in sorted(rows, key=natural_key)]


def label_size(label):
    """The text size of a label: the usual one, smaller for a name that would leave its column."""
    return min(LABEL_SIZE, LABEL_WIDTH / (max(1, len(label)) * LABEL_CHARACTER_WIDTH))


def layout(rows):
    """Where everything goes: (the models of the job, (the width, the depth) of the grid). The first row is the farthest from the
    viewer, a row starts at the left column, and the grid of cells is centred on the origin."""
    columns = max(len(paths) for _name, paths in rows)
    left = -(columns - 1) * COLUMN_STEP / 2
    far = (len(rows) - 1) * ROW_STEP / 2
    models = []
    for row, (name, paths) in enumerate(rows):
        y = far - row * ROW_STEP
        for column, path in enumerate(paths):
            x = left + column * COLUMN_STEP
            models.append({
                "file": str(Path(path).resolve()),
                "label": path.stem,
                "row": name,
                "position": [x, y + MODEL_OFFSET_Y],
                "labelPosition": [x, y + LABEL_OFFSET_Y],
                "labelSize": label_size(path.stem),
            })
    return models, (columns * COLUMN_STEP, len(rows) * ROW_STEP)


def view_of(width, depth):
    """The view that takes in a grid of `width` by `depth` with the models standing on it: what it looks at, from how far and how
    high."""
    elevation = math.radians(VIEW_ELEVATION_DEG)
    sine, cosine = math.sin(elevation), math.cos(elevation)
    half_width = VIEW_SENSOR_MM / 2 / VIEW_LENS_MM
    half_height = half_width * VIEW_ASPECT
    # Where the far top edge and the near bottom edge need the same distance: looking at the grid's middle, perspective would
    # leave the top of the frame empty and push the camera back
    middle = (MODEL_SIZE * (cosine + sine * half_height) - depth * cosine * half_height) / (2 * sine)
    distance = 0.0
    for x in (-width / 2, width / 2):
        for y in (-depth / 2, depth / 2):
            for z in (0.0, MODEL_SIZE):
                along = (y - middle) * cosine - z * sine
                above = (y - middle) * sine + z * cosine
                distance = max(distance, abs(x) / half_width - along, abs(above) / half_height - along)
    distance *= VIEW_MARGIN
    return {
        "center": [0.0, middle, 0.0],
        "distance": distance,
        "elevation": VIEW_ELEVATION_DEG,
        "lens": VIEW_LENS_MM,
        "sensor": VIEW_SENSOR_MM,
        "clipEnd": max(VIEW_CLIP_END_MIN, 4 * distance),
    }


def job_of(paths, out, texture_size):
    """What blender_scene.py builds: the file to write, the rows, every model with its place and the view."""
    rows = group_rows(paths)
    models, (width, depth) = layout(rows)
    return {
        "out": str(out),
        "textureSize": texture_size,
        "modelSize": MODEL_SIZE,
        "view": view_of(width, depth),
        "rows": [name for name, _paths in rows],
        "models": models,
    }


def _prepare(folder, out, texture_size, blender):
    """The files, the target and the Blender of a run; Refused before anything is started or written."""
    folder, out = Path(folder), Path(out)
    if not folder.is_dir():
        raise Refused(f"{folder} is not a folder")
    if out.suffix.lower() != SCENE_SUFFIX:
        raise Refused(f"{out} does not end in {SCENE_SUFFIX}")
    if texture_size < 1:
        raise Refused("the texture size must be 1 or more")
    paths = select_models(folder)
    if not paths:
        raise Refused(f"{folder} holds no {artgen_model.MODEL_SUFFIX} file")
    program = artgen_blender.find_blender(blender)
    if program is None:
        raise Refused(f"no Blender found: pass --blender or set {artgen_blender.BLENDER_SETTING} in tools/artgen/local.json")
    return paths, out.resolve(), program


def _object_of(line, prefix):
    try:
        value = json.loads(line[len(prefix):])
    except ValueError:
        return None
    return value if isinstance(value, dict) else None


def _discard(part):
    """The temporary scene and what Blender leaves beside it when it is stopped while saving."""
    for path in (part, part.with_name(part.name + "@"), part.with_name(part.name + "1")):
        try:
            path.unlink(missing_ok=True)
        except OSError:
            pass


def _follow(process, models, tell, answer):
    """Reads the script's output as it comes: a progress line per model into `tell` and `answer`; returns the final report (None
    when none came) and the last lines of everything else."""
    final = None
    tail = collections.deque(maxlen=TAIL_LINES)
    done = 0
    for raw in process.stdout:
        line = raw.decode("utf-8", "replace").rstrip()
        if line.startswith(MODEL_PREFIX):
            report = _object_of(line, MODEL_PREFIX)
            index = report.get("index") if report else None
            if not isinstance(index, int) or not 0 <= index < len(models):
                continue
            done += 1
            label = models[index]["label"]
            if report.get("ok") is True:
                answer["placed"].append(label)
                tell(f"[{done}/{len(models)}] {label}")
            else:
                reason = str(report.get("error") or "the import failed")
                answer["failed"].append({"label": label, "file": models[index]["file"], "error": reason})
                tell(f"[{done}/{len(models)}] {label}: failed: {reason}")
        elif line.startswith(REPORT_PREFIX):
            final = _object_of(line, REPORT_PREFIX)
        elif line:
            tail.append(line)
    return final, "\n".join(tail)[-artgen_blender.ERROR_TAIL:]


def _run(program, job, part, tell, answer):
    """Runs the script over `job`; None when `part` holds a finished scene, else the sentence of what went wrong."""
    limit = TIME_LIMIT_BASE_S + TIME_LIMIT_PER_MODEL_S * len(job["models"])
    with tempfile.TemporaryDirectory() as folder:
        job_file = Path(folder) / "job.json"
        job_file.write_text(json.dumps(job), encoding="utf-8")
        command = [str(program), "--background", "--factory-startup", "--python-exit-code", str(artgen_blender.EXIT_PYTHON_ERROR)]
        command += ["--python", str(SCRIPT), "--", "--job", str(job_file)]
        try:
            process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        except OSError as error:
            return f"{program} cannot be run: {error}"
        expired = threading.Event()

        def stop():
            expired.set()
            process.kill()

        timer = threading.Timer(limit, stop)
        timer.daemon = True
        timer.start()
        try:
            final, said = _follow(process, job["models"], tell, answer)
            code = process.wait()
        finally:
            timer.cancel()
            if process.poll() is None:  # an error or Ctrl+C on this side: Blender must not go on writing
                process.kill()
                process.wait()
            process.stdout.close()
    if expired.is_set():
        return f"{program} did not finish {len(job['models'])} models in {limit:g} s"
    if final is not None and final.get("ok") is False:
        return str(final.get("error") or "the scene was not made")
    if code != 0:
        return f"{program} exited with {code}" + (f": {said}" if said else "")
    if final is None or final.get("ok") is not True:
        return f"{program} printed no scene report" + (f": {said}" if said else "")
    if not answer["placed"]:
        return "no model could be placed"
    if not part.is_file():
        return f"{program} reported a scene but wrote no file"
    return None


def _make(paths, out, program, texture_size, tell):
    """The run of a prepared request: the answer of `build_scene`."""
    answer = {"ok": False, "placed": [], "failed": [], "error": None}
    part = out.with_name(f".{out.stem}.{os.getpid()}.part{out.suffix}")
    try:
        out.parent.mkdir(parents=True, exist_ok=True)
        answer["error"] = _run(program, job_of(paths, part, texture_size), part, tell, answer)
        if answer["error"] is None:
            os.replace(part, out)
            answer["ok"] = True
    except Exception as error:  # the caller is promised an answer, whatever the file system or the files do
        answer["error"] = f"{type(error).__name__}: {error}"
    finally:
        _discard(part)
    if not answer["ok"]:
        answer["placed"] = []  # no scene was written, so it holds no model
    return answer


def _tell_now(line):
    print(line, flush=True)


def build_scene(folder, out, texture_size=DEFAULT_TEXTURE_SIZE, blender=None, tell=_tell_now):
    """Makes the scene of the models under `folder` at `out` and answers {"ok", "placed", "failed", "error"}: `placed` the labels
    of the models in it, `failed` a {"label", "file", "error"} per model that could not be imported, `error` the sentence of a run
    that wrote nothing (a refusal too). `tell` gets one progress line per model. Nothing is raised, and a target of an earlier run
    stays unless this run succeeds."""
    try:
        paths, out, program = _prepare(folder, out, texture_size, blender)
    except (Refused, OSError) as error:
        return {"ok": False, "placed": [], "failed": [], "error": str(error)}
    return _make(paths, out, program, texture_size, tell)


def add_arguments(parser):
    """The command line of this module, also `artgen.py scene`."""
    parser.add_argument("folder", help="searched at any depth; the folder is only read")
    parser.add_argument("--out", required=True, help="the .blend to write")
    parser.add_argument("--texture-size", type=int, default=DEFAULT_TEXTURE_SIZE, help="the longest side of a texture in the scene")
    parser.add_argument("--blender", help="the Blender program")


def run_command(arguments):
    """The exit code of parsed arguments: 0 the scene is written (failed models are listed on stderr), 1 no scene, 2 refused before
    Blender."""
    try:
        paths, out, program = _prepare(arguments.folder, arguments.out, arguments.texture_size, arguments.blender)
    except (Refused, OSError) as error:
        print(f"model_scene: {error}", file=sys.stderr)
        return EXIT_REFUSED
    answer = _make(paths, out, program, arguments.texture_size, _tell_now)
    for failure in answer["failed"]:
        print(f"model_scene: {failure['file']} failed: {failure['error']}", file=sys.stderr)
    if not answer["ok"]:
        print(f"model_scene: {answer['error']}", file=sys.stderr)
        return EXIT_FAILED
    print(f"{out}: {len(answer['placed'])} models placed, {len(answer['failed'])} failed")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(prog="model_scene.py", description="A Blender scene with every .glb of a folder on a grid.")
    add_arguments(parser)
    return run_command(parser.parse_args(argv))


if __name__ == "__main__":
    sys.exit(main())
