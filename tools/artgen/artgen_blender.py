"""
Blender for the art pipeline (tools/artgen/model3d/CLAUDE.md, "Cleanup in Blender"): which Blender program to use and a run of the
cleanup script in it, headless. Blender is a separate program on the person's machine, never linked or shipped. Standard library
only; nothing here raises, a failure is the sentence of an answer.
"""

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


def _report_of(output):
    """The last report line of what the script printed as an object, None when there is none."""
    for line in reversed(output.decode("utf-8", "replace").splitlines()):
        if line.startswith(REPORT_PREFIX):
            try:
                report = json.loads(line[len(REPORT_PREFIX) :])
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


def clean_model(program, source, target, triangles=None, timeout=CLEAN_TIMEOUT_S, settings=None):
    """Cleans the `.glb` at `source` into `target` with the script of model3d/ in `program`: {"ok": True, "report": {...}} (the
    script's report: triangles, joints and images before and after, the bounding box) or {"ok": False, "error": "<one sentence>"}.
    `triangles` replaces the settings' budget, `settings` names another settings file. Blender writes beside `target` and the file is
    moved on success, so a failed run leaves no half file and a target of an earlier run is never taken for this one's. Nothing is
    raised."""
    target = Path(target)
    part = target.with_name(f".{target.stem}.{os.getpid()}.part{target.suffix}")
    command = [str(program), "--background", "--factory-startup", "--python-exit-code", str(EXIT_PYTHON_ERROR), "--python", str(SCRIPT)]
    command += ["--", "--input", str(Path(source).resolve()), "--output", str(part.resolve())]
    if triangles is not None:
        command += ["--triangles", str(triangles)]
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
        return _failed(f"{program} did not finish the cleanup in {timeout:g} s")
    except OSError as error:
        return _failed(f"{program} cannot be run: {error}")
    report = _report_of(run.stdout)
    try:
        if report is not None and report.get("ok") is False:
            return _failed(str(report.get("error") or "the cleanup failed"))
        if run.returncode != 0:
            said = _tail(run)
            return _failed(f"{program} exited with {run.returncode}" + (f": {said}" if said else ""))
        if report is None or report.get("ok") is not True:
            return _failed(f"{program} printed no cleanup report")
        if not part.is_file():
            return _failed(f"{program} reported a cleanup but wrote no file")
        os.replace(part, target)
    except OSError as error:
        return _failed(f"the cleaned file cannot be moved to {target}: {error}")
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
    return ", ".join(parts) or "cleaned"
