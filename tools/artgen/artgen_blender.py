"""
Blender for the art pipeline (tools/artgen/model3d/CLAUDE.md, "Cleanup in Blender"; model3d/rig/CLAUDE.md): which Blender
program to use and a run of the cleanup or the rigging script in it, headless. Blender is a separate program on the person's
machine, never linked or shipped. Standard library only; nothing here raises, a failure is the sentence of an answer.
"""

import hashlib
import json
import os
import re
import shutil
import subprocess
from pathlib import Path

import comfyui_check

# The key of tools/artgen/local.json
BLENDER_SETTING = "blenderProgram"
SCRIPT = Path(__file__).resolve().parent / "model3d" / "blender_clean.py"
# The line the script prints its report on (model3d/blender_clean.py)
REPORT_PREFIX = "ARTGEN_CLEAN "
# A decimate of a few hundred thousand triangles and an export take a minute or two
CLEAN_TIMEOUT_S = 600.0
RIG_SCRIPT = SCRIPT.parent / "rig" / "blender_rig.py"
# The line that script prints its report on
RIG_REPORT_PREFIX = "ARTGEN_RIG "
# A remesh, a weight solve and two clips of a dense model take a few minutes
RIG_TIMEOUT_S = 600.0
ERROR_TAIL = 300
# Blender's own name for a failed `--python` script; the script also prints the reason as a report
EXIT_PYTHON_ERROR = 1
MAC_PROGRAM = "/Applications/Blender.app/Contents/MacOS/Blender"
LINUX_PROGRAMS = ("/usr/bin/blender", "/snap/bin/blender")
WINDOWS_FOLDER = "Blender Foundation"


def _is_program(path):
    return bool(path) and os.path.isfile(path) and os.access(path, os.X_OK)


def _version_key(folder):
    """The numbers of a `Blender 4.2` folder name, so that 4.10 is newer than 4.2."""
    return [int(number) for number in re.findall(r"\d+", Path(folder).name)]


def standard_places():
    """Where an installer puts Blender, the newest first on Windows."""
    places = [MAC_PROGRAM, *LINUX_PROGRAMS]
    base = os.environ.get("ProgramFiles")
    if base:
        folders = sorted((Path(base) / WINDOWS_FOLDER).glob("Blender *"), key=_version_key, reverse=True)
        places = [str(folder / "blender.exe") for folder in folders] + places
    return places


def _local_setting():
    try:
        settings = json.loads(Path(comfyui_check.LOCAL_SETTINGS).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    value = settings.get(BLENDER_SETTING) if isinstance(settings, dict) else None
    return value if isinstance(value, str) and value else None


def find_blender(explicit=None):
    """The Blender program to run: `explicit`, else `blenderProgram` of local.json, else `blender` on PATH, else a standard place.
    Only an existing executable file counts, so a name that is not there falls through to the next; None when none is."""
    for candidate in (explicit, _local_setting(), shutil.which("blender"), *standard_places()):
        if _is_program(candidate):
            return str(candidate)
    return None


def _report_of(output, prefix):
    """The last report line of what the script printed as an object, None when there is none."""
    for line in reversed(output.decode("utf-8", "replace").splitlines()):
        if line.startswith(prefix):
            try:
                report = json.loads(line[len(prefix) :])
            except ValueError:
                return None
            return report if isinstance(report, dict) else None
    return None


def _tail(run):
    text = run.stderr.decode("utf-8", "replace").strip() or run.stdout.decode("utf-8", "replace").strip()
    return text[-ERROR_TAIL:]


def _failed(sentence):
    return {"ok": False, "error": sentence}


def _discard(path):
    try:
        path.unlink(missing_ok=True)
    except OSError:
        pass


def raw_record(name, data):
    """`raw` of a `cleanup` record: the file the cleanup started from."""
    return {"file": name, "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def clean_model(program, source, target, triangles=None, timeout=CLEAN_TIMEOUT_S, settings=None, collision_parts=None):
    """Cleans the `.glb` at `source` into `target` with the script of model3d/ in `program`: {"ok": True, "report": {...}} (the
    script's report: triangles, joints and images before and after, the bounding box) or {"ok": False, "error": "<one sentence>"}.
    `triangles` replaces the settings' budget, `collision_parts` their most collision parts, `settings` names another settings
    file. Blender writes beside `target` and the file is moved on success, so a failed run leaves no half file and a target of an
    earlier run is never taken for this one's. Nothing is raised."""
    arguments = [] if triangles is None else ["--triangles", str(triangles)]
    if collision_parts is not None:
        arguments += ["--collision-parts", str(collision_parts)]
    return _run_script(program, SCRIPT, REPORT_PREFIX, ("cleanup", "cleaned"), source, target, arguments, settings, timeout)


def rig_model(program, source, target, timeout=RIG_TIMEOUT_S, settings=None):
    """Rigs the static humanoid `.glb` at `source` into `target` with the script of model3d/rig/ in `program`, with the answer and
    the file handling of clean_model; the report holds the joints, the clips and the landmarks, and a model the script refuses
    has its sentence in `error`."""
    return _run_script(program, RIG_SCRIPT, RIG_REPORT_PREFIX, ("rigging", "rigged"), source, target, [], settings, timeout)


def _run_script(program, script, prefix, words, source, target, arguments, settings, timeout):
    """A run of `script` that reports on a line starting with `prefix`; `words` are the step and what it makes, for the sentences."""
    step, made = words
    target = Path(target)
    part = target.with_name(f".{target.stem}.{os.getpid()}.part{target.suffix}")
    command = [str(program), "--background", "--factory-startup", "--python-exit-code", str(EXIT_PYTHON_ERROR), "--python", str(script)]
    command += ["--", "--input", str(Path(source).resolve()), "--output", str(part.resolve()), *arguments]
    if settings is not None:
        command += ["--settings", str(Path(settings).resolve())]
    try:
        target.parent.mkdir(parents=True, exist_ok=True)
    except OSError as error:
        return _failed(f"the folder of {target} cannot be made: {error}")
    try:
        run = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=timeout, check=False)
    except subprocess.TimeoutExpired:
        _discard(part)
        return _failed(f"{program} did not finish the {step} in {timeout:g} s")
    except OSError as error:
        return _failed(f"{program} cannot be run: {error}")
    report = _report_of(run.stdout, prefix)
    try:
        if report is not None and report.get("ok") is False:
            return _failed(str(report.get("error") or f"the {step} failed"))
        if run.returncode != 0:
            said = _tail(run)
            return _failed(f"{program} exited with {run.returncode}" + (f": {said}" if said else ""))
        if report is None or report.get("ok") is not True:
            return _failed(f"{program} printed no {step} report")
        if not part.is_file():
            return _failed(f"{program} reported a {step} but wrote no file")
        os.replace(part, target)
    except OSError as error:
        return _failed(f"the {made} file cannot be moved to {target}: {error}")
    finally:
        _discard(part)
    return {"ok": True, "report": report}


def summary(report):
    """What a cleanup changed, in one line: `triangles 300000 -> 19800, joints 200 -> 128`."""
    parts = []
    for key in ("triangles", "joints"):
        counts = report.get(key)
        if isinstance(counts, dict) and "before" in counts and "after" in counts:
            parts.append(f"{key} {counts['before']} -> {counts['after']}")
    collision = report.get("collision")
    if isinstance(collision, dict) and "parts" in collision:
        parts.append(f"collision parts {collision['parts']}")
    return ", ".join(parts) or "cleaned"
