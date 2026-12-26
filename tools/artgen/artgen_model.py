"""
A model file of the art pipeline (tools/artgen/model3d/CLAUDE.md): what the engine program does with a `.glb` (its own verdict on it,
its levels of detail) and which program that is. Standard library only.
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

LODS_FLAG = "--make-model-lods="
LODS_OUTPUT_FLAG = "--model-lods-out="
# The keys of a preset's `cleanup.lods` and the flag of each (BECore/Model/ModelLodCommand.h)
LODS_FLAGS = {"levels": "--model-lods-levels=", "ratios": "--model-lods-ratios=", "screenSizes": "--model-lods-screens="}
LODS_TIMEOUT_S = 120.0
NO_PROGRAM_FOR_LODS = f"no engine program (--engine, or \"{ENGINE_SETTING}\" of local.json): no levels of detail are made"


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


def _ask(program, arguments, timeout, wanted):
    """(answer, None) of a mode of the engine program that prints one JSON line, else (None, why there is no `wanted`)."""
    command = [str(program), *arguments]
    try:
        run = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL, timeout=timeout, check=False)
    except subprocess.TimeoutExpired:
        return None, f"{program} gave no {wanted} in {timeout:g} s"
    except OSError as error:
        return None, f"{program} cannot be run: {error}"
    answer = _answer_of(run.stdout)
    if answer is None or run.returncode != (EXIT_READ if answer["ok"] else EXIT_REFUSED):
        said = run.stderr.decode("utf-8", "replace").strip()[-ERROR_TAIL:]
        return None, f"{program} gave no {wanted} (exit {run.returncode})" + (f": {said}" if said else "")
    return answer, None


def check_model(program, path, timeout=CHECK_TIMEOUT_S):
    """The engine's verdict on the model file at `path`, in the shape of a provenance's `checks`: {"passed", "failed", "metrics"} of a
    file it read, with "error" (the sentence of ImportGlb) when it refused it; {"passed": None, "error"} when the program gave no
    verdict. Nothing is raised."""
    answer, error = _ask(program, [f"{CHECK_FLAG}{Path(path).resolve()}"], timeout, "verdict")
    if answer is None:
        return {"passed": None, "error": error}
    if not answer["ok"]:
        return {"passed": False, "failed": [CHECK_NAME], "error": str(answer.get("error", "")), "metrics": {}}
    return {"passed": True, "failed": [], "metrics": {key: value for key, value in answer.items() if key != "ok"}}


def make_lods(program, path, lods=None, timeout=LODS_TIMEOUT_S):
    """Has the engine write levels of detail into the model file at `path`. `lods` holds the keys of LODS_FLAGS a preset or a command
    asks for; what it leaves out is the engine's default. {"ok": True, "levels", "warnings"}, or {"ok": False, "error"} with the file
    as it was (the program writes it whole or not at all). Nothing is raised."""
    target = Path(path).resolve()
    arguments = [f"{LODS_FLAG}{target}", f"{LODS_OUTPUT_FLAG}{target}"]
    for name, value in (lods or {}).items():
        arguments.append(LODS_FLAGS[name] + ",".join(str(item) for item in (value if isinstance(value, list) else [value])))
    answer, error = _ask(program, arguments, timeout, "levels of detail")
    if answer is None:
        return {"ok": False, "error": error}
    if not answer["ok"]:
        return {"ok": False, "error": str(answer.get("error", ""))}
    if not isinstance(answer.get("levels"), list):
        return {"ok": False, "error": f"{program} answered no levels of detail"}
    return {"ok": True, "levels": answer["levels"], "warnings": answer.get("warnings", [])}


def asks_for_levels(lods):
    """Whether `lods` (None: the engine's defaults) asks for a level besides level 0. Without `levels` the count follows from a list,
    as the engine takes it."""
    lods = lods or {}
    if "levels" in lods:
        return lods["levels"] > 1
    return "ratios" in lods or len(lods.get("screenSizes", ())) != 1


def cleanup_lods(program, path, lods):
    """The `lods` of the `cleanup` record of the model just cleaned at `path`, whose levels this makes: None when none are asked
    for, a record that says so without a program."""
    if not asks_for_levels(lods):
        return None
    if not program:
        return {"ok": False, "error": NO_PROGRAM_FOR_LODS}
    return make_lods(program, path, lods)


def lods_lines(record):
    """What a command says of a `cleanup.lods` record, one string a line; nothing for None."""
    if record is None:
        return []
    if not record["ok"]:
        return [f"no levels of detail: {record['error']}"]
    triangles = ", ".join(str(level.get("triangles", "?")) for level in record["levels"])
    return [f"levels of detail: {triangles} triangles", *(f"warning: {warning}" for warning in record["warnings"])]
