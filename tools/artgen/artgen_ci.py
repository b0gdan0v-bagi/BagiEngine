"""
The `artgen` pipeline of a game's pipelines.toml (tools/artgen/ci/CLAUDE.md): `block()` writes it from the game's presets and
`check()` says what of an existing file no longer fits the presets or the script, so a game's own test can hold it (`artgen.py
pipeline --check`). Standard library only; reading TOML needs Python 3.11 (`tomllib`), writing does not.

The block has two forms. In the env form the param `subject` is free text and the job `generate` reads it from `env.ARTGEN_SUBJECT`.
With a `todo_tag` the param carries `todo = { area = "artgen", tag = ... }` (a typed text or `todo:<id>` of an open entry): its raw
value is `todo:<id>`, so the job reads the text from the file the CI writes, `${params.subject.file}`, and has no `env`.
"""

import json
import re
from pathlib import Path

import artgen_preset
import artgen_providers

DEFAULT_PIPELINE = "artgen"
DEFAULT_ENGINE_DIR = "engine"
SCRIPT = "tools/artgen/ci_generate.py"
# The step of the pipeline that takes its models from a folder of the machine's inbox
FOLDER_SCRIPT = "tools/artgen/ci_folder.py"
# The free text of a run reaches its script through these variables only; defined here so that the scripts and the pipeline agree
SUBJECT_ENV = "ARTGEN_SUBJECT"
FOLDER_ENV = "ARTGEN_FOLDER"
# The folder of a run, `/`-separated as a pipeline's `artifacts` path writes it; ci_generate.py writes into it
CI_OUT = "artgen/out/ci"
# A run of 3D models hands on two folders more, each named after the folder of its pictures (artgen_ci_models.py)
SCENE_SUFFIX = "-scene"
MODELS_SUFFIX = "-models"
CI_SCENE_OUT = CI_OUT + SCENE_SUFFIX
CI_MODELS_OUT = CI_OUT + MODELS_SUFFIX
# The most pictures the CI takes in one folder
MAX_PICTURES = 500
MACHINE_LABEL = "comfyui"
TIMEOUT_MINUTES = 240
PICTURES_DAYS = 30
COUNT_OPTIONS = ["1", "2", "4", "8", "16", "32", "64"]
DEFAULT_COUNT = "4"
SUBJECT_PARAM = "${params.subject}"
# The file of a param that has `todo`: UTF-8 text of the entry, written by the CI; the only way a todo param reaches a step
SUBJECT_FILE_PARAM = "${params.subject.file}"
SUBJECT_FILE_ARGS = f"--subject-file {SUBJECT_FILE_PARAM}"
# The area of the todo store whose entries are the subjects, and the CI's rule for a `tag`
TODO_AREA = "artgen"
TODO_TAG = re.compile(r"[a-z0-9][a-z0-9-]{0,39}")
# The parameters a step may name: the subject is free text and goes through the environment (or the file of a todo param) only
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


def model_presets(game_root):
    """Those of `local_presets` that make 3D models."""
    presets = artgen_preset.find_presets(game_root)
    return [name for name in local_presets(game_root) if presets[name].kind == artgen_preset.KIND_MODEL]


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


def _tag_problem(tag):
    return None if isinstance(tag, str) and TODO_TAG.fullmatch(tag) else f"the todo tag must be 1 to 40 of a-z 0-9 - and start with a letter or a digit, not {tag!r}"


def block(game_root, engine_dir=DEFAULT_ENGINE_DIR, pipeline=DEFAULT_PIPELINE, title=None, todo_tag=None):
    """The TOML of the pipeline `pipeline` for the game at `game_root`: one preset option per local preset of the game. With
    `todo_tag` the subject is a todo param of the area TODO_AREA and that tag, read from its file (the module docstring)."""
    if not PIPELINE_NAME.match(pipeline):
        raise PipelineError(f"the pipeline name must be 1 or more of A-Z a-z 0-9 _ -, not {pipeline!r}")
    if todo_tag is not None and _tag_problem(todo_tag):
        raise PipelineError(_tag_problem(todo_tag))
    presets = local_presets(game_root)
    if not presets:
        raise PipelineError("the game has no ComfyUI preset of its own in artgen/presets/: a pipeline needs one to offer")
    title = title or Path(game_root).resolve().name
    base = f"pipelines.{pipeline}"
    step = f"${{python}} {engine_dir}/{SCRIPT} --game-root . --preset ${{params.preset}} --count ${{params.count}}"
    if todo_tag is None:
        subject_title = "Subject (free text: what to draw or to sound)"
        subject_extra = []
        job_subject = [f"env = {{ {SUBJECT_ENV} = {_quote(SUBJECT_PARAM)} }}"]
    else:
        subject_title = f"Subject (free text, or an open entry of the area {TODO_AREA} with the tag {todo_tag})"
        subject_extra = [f"todo = {{ area = {_quote(TODO_AREA)}, tag = {_quote(todo_tag)} }}"]
        job_subject = []
        step = f"{step} {SUBJECT_FILE_ARGS}"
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
        f"title = {_quote(subject_title)}",
        'default = ""',
        *subject_extra,
        "",
        f"[{base}.params.count]",
        f'title = "How many of each ({COUNT_OPTIONS[0]} to {COUNT_OPTIONS[-1]})"',
        f"default = {_quote(DEFAULT_COUNT)}",
        f"options = {_array(COUNT_OPTIONS)}",
        "",
        f"[{base}.jobs.generate]",
        'title = "Generate on ComfyUI"',
        f"runs-on = {_array([MACHINE_LABEL])}",
        f"timeout-minutes = {TIMEOUT_MINUTES}",
        *job_subject,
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
        if not (isinstance(option, str) and re.fullmatch(r"[0-9]{1,3}", option) and 1 <= int(option) <= int(COUNT_OPTIONS[-1])):
            problems.append(f"{key}.options: {option!r} is not a whole number from 1 to {COUNT_OPTIONS[-1]}")


def _check_steps(job, key, problems, todo=False, reads_file=False):
    """The `${params.X}` of the steps. `todo`: the subject param has `todo`; `reads_file`: this is the job that may name its file."""
    steps = job.get("steps", [])
    if not isinstance(steps, list) or not all(isinstance(step, str) for step in steps):
        problems.append(f"{key}.steps: must be a list of commands")
        return []
    for step in steps:
        for name in PARAM_USE.findall(step):
            if name == "subject":
                how = f"read {SUBJECT_FILE_PARAM}" if todo else f"it goes through env.{SUBJECT_ENV}"
                problems.append(f"{key}.steps: ${{params.subject}} is spliced into a command ({step!r}): {how}")
            elif name == "subject.file":
                if not todo:
                    problems.append(f"{key}.steps: {SUBJECT_FILE_PARAM} needs `todo` on params.subject: the CI refuses the file of a param without it ({step!r})")
                elif not reads_file:
                    problems.append(f"{key}.steps: {SUBJECT_FILE_PARAM} is named outside the generate job: one node names a todo param ({step!r})")
            elif name not in STEP_PARAMS:
                problems.append(f"{key}.steps: ${{params.{name}}} is not one of {', '.join(STEP_PARAMS)} ({step!r})")
    return steps


def _check_generate(job, key, engine_dir, problems, todo=False):
    if MACHINE_LABEL not in (job.get("runs-on") if isinstance(job.get("runs-on"), list) else []):
        problems.append(f"{key}.runs-on: must hold \"{MACHINE_LABEL}\", the machine with ComfyUI")
    if type(job.get("timeout-minutes")) is not int:
        problems.append(f"{key}.timeout-minutes: missing (a run must end)")
    if todo:
        if SUBJECT_ENV in (_table(job, "env") or {}):
            problems.append(f"{key}.env.{SUBJECT_ENV}: must be absent: a second naming of a todo param would carry `todo:<id>`, the text is in {SUBJECT_FILE_PARAM}")
    elif _table(job, "env") is None or job["env"].get(SUBJECT_ENV) != SUBJECT_PARAM:
        problems.append(f"{key}.env.{SUBJECT_ENV}: must be exactly \"{SUBJECT_PARAM}\"")
    steps = _check_steps(job, key, problems, todo, reads_file=True)
    script = f"{engine_dir}/{SCRIPT}"
    if not any(script in step for step in steps):
        problems.append(f"{key}.steps: no step runs {script}")
    if todo and not any(SUBJECT_FILE_ARGS in step for step in steps):
        problems.append(f"{key}.steps: no step has `{SUBJECT_FILE_ARGS}`: the todo param is read from its file")
    artifacts = _table(job, "artifacts")
    if not artifacts:
        problems.append(f"{key}.artifacts: missing, the images are not handed on")
    else:
        for name, artifact in artifacts.items():
            if artifact != ARTIFACT:
                problems.append(f"{key}.artifacts.{name}: must be {{ path = \"{ARTIFACT['path']}\", kind = \"{ARTIFACT['kind']}\" }}")
    if "long-run" in job:
        problems.append(f"{key}.long-run: a generation is a job of the CI, not a long run")


def _check_pick(job, key, problems, todo=False):
    if job.get("needs") != ["generate"]:
        problems.append(f"{key}.needs: must be [\"generate\"]")
    if not isinstance(job.get("gate"), str) or not job["gate"].strip():
        problems.append(f"{key}.gate: missing, nobody picks")
    _check_steps(job, key, problems, todo)


def _check_subject_param(param, key, todo_tag, problems):
    """Whether the param is a todo param (the form of the block); its `todo` table is held, and `todo_tag` demanded when given."""
    if "todo" not in param:
        if todo_tag is not None:
            problems.append(f"{key}.todo: missing, the pipeline must read todo entries of the tag '{todo_tag}' (`artgen.py pipeline --todo-tag {todo_tag}` prints it)")
        return False
    todo = param["todo"]
    if not isinstance(todo, dict):
        problems.append(f"{key}.todo: must be a table {{ area = \"{TODO_AREA}\", tag = ... }}")
        return True
    if todo.get("area") != TODO_AREA:
        problems.append(f"{key}.todo.area: must be \"{TODO_AREA}\", not {todo.get('area')!r}")
    tag = todo.get("tag")
    if _tag_problem(tag):
        problems.append(f"{key}.todo.tag: {_tag_problem(tag)}")
    elif todo_tag is not None and tag != todo_tag:
        problems.append(f"{key}.todo.tag: is {tag!r}, the pipeline must read the tag {todo_tag!r}")
    return True


def check(pipelines_file, game_root, engine_dir=DEFAULT_ENGINE_DIR, pipeline=DEFAULT_PIPELINE, todo_tag=None):
    """What of the file's pipeline `pipeline` does not fit the game's presets and the script, one sentence each, naming its key; an
    empty list when it holds. `engine_dir` is where the game's steps find the script. The form is the file's own (a `todo` on the
    param `subject` or none); `todo_tag` also demands the todo form with exactly that tag."""
    import tomllib

    if todo_tag is not None and _tag_problem(todo_tag):
        return [_tag_problem(todo_tag)]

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
    todo = _check_subject_param(params["subject"], f"{base}.params.subject", todo_tag, problems) if _table(params, "subject") else False
    for name in ("generate", "pick"):
        job = _table(jobs, name)
        if job is None:
            problems.append(f"{base}.jobs.{name}: missing")
        elif name == "generate":
            _check_generate(job, f"{base}.jobs.{name}", engine_dir, problems, todo)
        else:
            _check_pick(job, f"{base}.jobs.{name}", problems, todo)
    for name, job in jobs.items():
        if name not in ("generate", "pick") and isinstance(job, dict):
            _check_steps(job, f"{base}.jobs.{name}", problems, todo)
    return problems
