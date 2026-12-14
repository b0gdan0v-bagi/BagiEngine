"""
A model file of the art pipeline (tools/artgen/model3d/CLAUDE.md): the engine's own verdict on a `.glb`, and which engine program
gives it. Standard library only.
"""

import json
import subprocess
from pathlib import Path

import comfyui_check

# The key of tools/artgen/local.json
ENGINE_SETTING = "engineProgram"
MODEL_SUFFIX = ".glb"
CHECK_FLAG = "--check-model="
# The name of the check in a verdict's `failed`
CHECK_NAME = "import"
# The program's exit code of each answer (BECore/Model/ModelCheckCommand.h)
EXIT_READ = 0
EXIT_REFUSED = 1
CHECK_TIMEOUT_S = 60.0
ERROR_TAIL = 300


def engine_program(explicit=None):
    """The engine program that judges models: `explicit`, else `engineProgram` of local.json; None when neither names one (a
    settings file that cannot be read names none)."""
    if explicit:
        return str(explicit)
    try:
        settings = json.loads(Path(comfyui_check.LOCAL_SETTINGS).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    value = settings.get(ENGINE_SETTING) if isinstance(settings, dict) else None
    return value if isinstance(value, str) and value else None


def _answer_of(output):
    """The verdict object of what the program printed (its last line), None when there is none."""
    lines = output.decode("utf-8", "replace").strip().splitlines()
    try:
        answer = json.loads(lines[-1]) if lines else None
    except ValueError:
        return None
    return answer if isinstance(answer, dict) and isinstance(answer.get("ok"), bool) else None


def check_model(program, path, timeout=CHECK_TIMEOUT_S):
    """The engine's verdict on the model file at `path`, in the shape of a provenance's `checks`: {"passed", "failed", "metrics"} of a
    file it read, with "error" (the sentence of ImportGlb) when it refused it; {"passed": None, "error"} when the program gave no
    verdict. Nothing is raised."""
    command = [str(program), f"{CHECK_FLAG}{Path(path).resolve()}"]
    try:
        run = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=timeout, check=False)
    except subprocess.TimeoutExpired:
        return {"passed": None, "error": f"{program} gave no verdict in {timeout:g} s"}
    except OSError as error:
        return {"passed": None, "error": f"{program} cannot be run: {error}"}
    answer = _answer_of(run.stdout)
    if answer is None or run.returncode != (EXIT_READ if answer["ok"] else EXIT_REFUSED):
        said = run.stderr.decode("utf-8", "replace").strip()[-ERROR_TAIL:]
        return {"passed": None, "error": f"{program} gave no verdict (exit {run.returncode})" + (f": {said}" if said else "")}
    if not answer["ok"]:
        return {"passed": False, "failed": [CHECK_NAME], "error": str(answer.get("error", "")), "metrics": {}}
    return {"passed": True, "failed": [], "metrics": {key: value for key, value in answer.items() if key != "ok"}}
