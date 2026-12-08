"""
The `artgen` pipeline of a game's pipelines.toml (tools/artgen/ci/CLAUDE.md): `block()` writes it from the game's presets and
`check()` says what of an existing file no longer fits the presets or the script, so a game's own test can hold it (`artgen.py
pipeline --check`). Standard library only; reading TOML needs Python 3.11 (`tomllib`), writing does not.
"""

import json
import re
from pathlib import Path

import artgen_preset
import artgen_providers

DEFAULT_PIPELINE = "artgen"
DEFAULT_ENGINE_DIR = "engine"
SCRIPT = "tools/artgen/ci_generate.py"
# The subject of a run reaches the script through this variable only; defined here so that the script and the pipeline agree
SUBJECT_ENV = "ARTGEN_SUBJECT"
# The folder of a run, `/`-separated as a pipeline's `artifacts` path writes it; ci_generate.py writes into it
CI_OUT = "artgen/out/ci"
MACHINE_LABEL = "comfyui"
TIMEOUT_MINUTES = 120
PICTURES_DAYS = 30
COUNT_OPTIONS = ["1", "2", "4", "8", "16"]
DEFAULT_COUNT = "4"
SUBJECT_PARAM = "${params.subject}"
# The parameters a step may name: the subject is free text and goes through the environment only
STEP_PARAMS = ("preset", "count")
PARAM_USE = re.compile(r"\$\{params\.([^}]*)\}")
PIPELINE_NAME = re.compile(r"^[A-Za-z0-9_-]+$")
GATE_TEXT = "Mark the good ones. Approve ends the picking."
ARTIFACT = {"path": CI_OUT, "kind": "images"}


class PipelineError(Exception):
    """A block that cannot be written."""


def local_presets(game_root):
    """The names of the game's own presets that a CI machine can run: not broken, made by a provider set up on the machine."""
    return sorted(
        name for name, preset in artgen_preset.find_presets(game_root).items()
        if not isinstance(preset, Exception) and preset.source == artgen_preset.SOURCE_GAME and _is_local(preset)
    )


def _is_local(preset):
    return artgen_providers.spec_of(preset.provider, preset.name).capabilities.local_setup


def why_not_offered(game_root, name):
    """Why a preset name cannot be an option of the pipeline, for the sentence of a check."""
    preset = artgen_preset.find_presets(game_root).get(name)
    if preset is None:
        return "does not exist"
    if isinstance(preset, Exception):
        return "is broken"
    if preset.source != artgen_preset.SOURCE_GAME:
        return "is only a starter of the engine, not a preset of the game"
    return None if _is_local(preset) else "is paid, and a paid provider cannot run from the CI"


def _quote(text):
    # A JSON string is a TOML basic string
    return json.dumps(text)


def _array(values):
    return "[" + ", ".join(_quote(value) for value in values) + "]"


def block(game_root, engine_dir=DEFAULT_ENGINE_DIR, pipeline=DEFAULT_PIPELINE, title=None):
    """The TOML of the pipeline `pipeline` for the game at `game_root`: one preset option per local preset of the game."""
    if not PIPELINE_NAME.match(pipeline):
        raise PipelineError(f"the pipeline name must be 1 or more of A-Z a-z 0-9 _ -, not {pipeline!r}")
    presets = local_presets(game_root)
    if not presets:
        raise PipelineError("the game has no ComfyUI preset of its own in artgen/presets/: a pipeline needs one to offer")
    title = title or Path(game_root).resolve().name
    base = f"pipelines.{pipeline}"
    step = f"${{python}} {engine_dir}/{SCRIPT} --game-root . --preset ${{params.preset}} --count ${{params.count}}"
    return "\n".join([
        f"[{base}]",
        f"title = {_quote(f'{title}: generate art or sounds on the GPU, pick the good ones')}",
        'priority = "low"',
        f"pictures-days = {PICTURES_DAYS}",
        "",
        f"[{base}.params.preset]",
        'title = "Preset (the game\'s ComfyUI presets)"',
        f"default = {_quote(presets[0])}",
        f"options = {_array(presets)}",
        "",
        f"[{base}.params.subject]",
        'title = "Subject (free text: what to draw or to sound)"',
        'default = ""',
        "",
        f"[{base}.params.count]",
        f'title = "How many ({COUNT_OPTIONS[0]} to {COUNT_OPTIONS[-1]})"',
        f"default = {_quote(DEFAULT_COUNT)}",
        f"options = {_array(COUNT_OPTIONS)}",
        "",
        f"[{base}.jobs.generate]",
        'title = "Generate on ComfyUI"',
        f"runs-on = {_array([MACHINE_LABEL])}",
        f"timeout-minutes = {TIMEOUT_MINUTES}",
        f"env = {{ {SUBJECT_ENV} = {_quote(SUBJECT_PARAM)} }}",
        f"steps = [{_quote(step)}]",
        f"artifacts = {{ art = {{ path = {_quote(ARTIFACT['path'])}, kind = {_quote(ARTIFACT['kind'])} }} }}",
        "",
        f"[{base}.jobs.pick]",
        'title = "Pick the good ones"',
        'needs = ["generate"]',
        f"gate = {_quote(GATE_TEXT)}",
        "",
    ])


def _table(parent, key):
    value = parent.get(key) if isinstance(parent, dict) else None
    return value if isinstance(value, dict) else None


def _check_preset_param(param, game_root, key, problems):
    options = param.get("options")
    if not isinstance(options, list) or not all(isinstance(option, str) for option in options):
        problems.append(f"{key}.options: must be a list of the game's preset names")
        return
    local = set(local_presets(game_root))
    for name in sorted(local - set(options)):
        problems.append(f"{key}.options: the game's preset '{name}' is missing (run `artgen.py pipeline` for the block)")
    for name in options:
        reason = why_not_offered(game_root, name)
        if reason:
            problems.append(f"{key}.options: '{name}' {reason}")
    if param.get("default") not in options:
        problems.append(f"{key}.default: {param.get('default')!r} is not one of the options")


def _check_count_param(param, key, problems):
    options = param.get("options")
    if not isinstance(options, list) or not options:
        problems.append(f"{key}.options: must list the counts offered")
        return
    for option in options:
        if not (isinstance(option, str) and re.fullmatch(r"[0-9]{1,3}", option) and 1 <= int(option) <= 16):
            problems.append(f"{key}.options: {option!r} is not a whole number from 1 to 16")


def _check_steps(job, key, problems):
    steps = job.get("steps", [])
    if not isinstance(steps, list) or not all(isinstance(step, str) for step in steps):
        problems.append(f"{key}.steps: must be a list of commands")
        return []
    for step in steps:
        for name in PARAM_USE.findall(step):
            if name == "subject":
                problems.append(f"{key}.steps: ${{params.subject}} is spliced into a command ({step!r}): it goes through env.{SUBJECT_ENV}")
            elif name not in STEP_PARAMS:
                problems.append(f"{key}.steps: ${{params.{name}}} is not one of {', '.join(STEP_PARAMS)} ({step!r})")
    return steps


def _check_generate(job, key, engine_dir, problems):
    if MACHINE_LABEL not in (job.get("runs-on") if isinstance(job.get("runs-on"), list) else []):
        problems.append(f"{key}.runs-on: must hold \"{MACHINE_LABEL}\", the machine with ComfyUI")
    if type(job.get("timeout-minutes")) is not int:
        problems.append(f"{key}.timeout-minutes: missing (a run must end)")
    if _table(job, "env") is None or job["env"].get(SUBJECT_ENV) != SUBJECT_PARAM:
        problems.append(f"{key}.env.{SUBJECT_ENV}: must be exactly \"{SUBJECT_PARAM}\"")
    steps = _check_steps(job, key, problems)
    script = f"{engine_dir}/{SCRIPT}"
    if not any(script in step for step in steps):
        problems.append(f"{key}.steps: no step runs {script}")
    artifacts = _table(job, "artifacts")
    if not artifacts:
        problems.append(f"{key}.artifacts: missing, the images are not handed on")
    else:
        for name, artifact in artifacts.items():
            if artifact != ARTIFACT:
                problems.append(f"{key}.artifacts.{name}: must be {{ path = \"{ARTIFACT['path']}\", kind = \"{ARTIFACT['kind']}\" }}")
    if "long-run" in job:
        problems.append(f"{key}.long-run: a generation is a job of the CI, not a long run")


def _check_pick(job, key, problems):
    if job.get("needs") != ["generate"]:
        problems.append(f"{key}.needs: must be [\"generate\"]")
    if not isinstance(job.get("gate"), str) or not job["gate"].strip():
        problems.append(f"{key}.gate: missing, nobody picks")
    _check_steps(job, key, problems)


def check(pipelines_file, game_root, engine_dir=DEFAULT_ENGINE_DIR, pipeline=DEFAULT_PIPELINE):
    """What of the file's pipeline `pipeline` does not fit the game's presets and the script, one sentence each, naming its key; an
    empty list when it holds. `engine_dir` is where the game's steps find the script."""
    import tomllib

    path = Path(pipelines_file)
    try:
        document = tomllib.loads(path.read_text(encoding="utf-8"))
    except OSError as error:
        return [f"{path}: cannot be read: {error}"]
    except tomllib.TOMLDecodeError as error:
        return [f"{path}: is not TOML: {error}"]
    base = f"pipelines.{pipeline}"
    node = _table(_table(document, "pipelines"), pipeline)
    if node is None:
        return [f"{base}: missing in {path}"]
    problems = []
    params = _table(node, "params") or {}
    jobs = _table(node, "jobs") or {}
    for name in ("preset", "count", "subject"):
        if _table(params, name) is None:
            problems.append(f"{base}.params.{name}: missing")
    if _table(params, "preset"):
        _check_preset_param(params["preset"], game_root, f"{base}.params.preset", problems)
    if _table(params, "count"):
        _check_count_param(params["count"], f"{base}.params.count", problems)
    for name in ("generate", "pick"):
        job = _table(jobs, name)
        if job is None:
            problems.append(f"{base}.jobs.{name}: missing")
        elif name == "generate":
            _check_generate(job, f"{base}.jobs.{name}", engine_dir, problems)
        else:
            _check_pick(job, f"{base}.jobs.{name}", problems)
    for name, job in jobs.items():
        if name not in ("generate", "pick") and isinstance(job, dict):
            _check_steps(job, f"{base}.jobs.{name}", problems)
    return problems
