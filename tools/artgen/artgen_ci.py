"""
The `artgen` pipeline of an app's pipelines.toml (tools/artgen/ci/CLAUDE.md): `block()` writes it from the app's presets (with a
model preset, `artgen-folder` too) and `check()` says what of an existing file no longer fits the presets or the scripts, so an
app's own test can hold it (`artgen.py pipeline --check`). `engine_block()` and `check_engine()` are the same for the engine's own
pipeline, which any project orders from (`--engine`). Standard library only; reading TOML needs Python 3.11 (`tomllib`),
writing does not.

The block has two forms. In the env form the param `subject` is free text and the job `generate` reads it from `env.ARTGEN_SUBJECT`.
With a `todo_tag` the param carries `todo = { area = "artgen", tag = ... }` (a typed text or `todo:<id>` of an open entry): its raw
value is `todo:<id>`, so the job reads the text from the file the CI writes, `${params.subject.file}`, and has no `env`.
"""

import json
import re
from collections import namedtuple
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
# The engine's pipeline: the project an order is for comes from a param of the page, through the environment only
APP_ENV = "ARTGEN_APP"
APP_PARAM = "${params.app}"
# The todo tag of the engine's own orders (an app's are tagged by the app)
ENGINE_TAG = "engine"
ENGINE_PRESET = "sprite"
# The folder of a run, `/`-separated as a pipeline's `artifacts` path writes it; ci_generate.py writes into it
CI_OUT = "artgen/out/ci"
# A run of 3D models hands on two folders more, each named after the folder of its pictures (artgen_ci_models.py)
SCENE_SUFFIX = "-scene"
MODELS_SUFFIX = "-models"
CI_SCENE_OUT = CI_OUT + SCENE_SUFFIX
CI_MODELS_OUT = CI_OUT + MODELS_SUFFIX
# The job of the engine's pipeline that packs the picks of its run (ci_pack.py) and the zip it hands on
PACK_SCRIPT = "tools/artgen/ci_pack.py"
CI_PICKED = "artgen/out/picked.zip"
PACK_TIMEOUT_MINUTES = 30
# The most pictures the CI takes in one folder
MAX_PICTURES = 500
MACHINE_LABEL = "comfyui"
TIMEOUT_MINUTES = 240
PICTURES_DAYS = 30
COUNT_OPTIONS = ["1", "2", "4", "8", "16", "32", "64"]
DEFAULT_COUNT = "4"
# The counts a run takes, of each object: any number up to the largest option, since `options` do not bind a run of the API
MIN_COUNT = 1
MAX_CI_COUNT = int(COUNT_OPTIONS[-1])
COUNT_TEXT = re.compile(r"[0-9]{1,3}")
# The most characters of a subject read from a file, and of each object of a list
MAX_FILE_SUBJECT = 500
# The name of an object of a run that makes many: a file stem and, with `_<n>`, a sprite's name
OBJECT_NAME = r"[A-Za-z0-9_-]{1,48}"
Item = namedtuple("Item", "name preset text")  # `name` "": the subject's slug; `preset` "": the run's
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
# What a run of 3D models hands on, by the names of the pipeline's `artifacts` (artgen_ci_models.py)
MODEL_ARTIFACTS = {"art": ARTIFACT, "scene": CI_SCENE_OUT, "models": CI_MODELS_OUT}
# The second pipeline of an app with a model preset is named after the first; its one param is the folder of the inbox
FOLDER_PIPELINE_SUFFIX = "-folder"
FOLDER_PARAM = "${params.folder}"


class PipelineError(Exception):
    """A block that cannot be written."""


def local_presets(app_root):
    """The names of the app's own presets that a CI machine can run: not broken, made by a provider set up on the machine."""
    return sorted(
        name for name, preset in artgen_preset.find_presets(app_root).items()
        if not isinstance(preset, Exception) and preset.source == artgen_preset.SOURCE_APP and _is_local(preset)
    )


def model_presets(app_root):
    """Those of `local_presets` that make 3D models."""
    presets = artgen_preset.find_presets(app_root)
    return [name for name in local_presets(app_root) if presets[name].kind == artgen_preset.KIND_MODEL]


def _is_local(preset):
    return artgen_providers.spec_of(preset.provider, preset.name).capabilities.local_setup


def engine_presets():
    """The engine's starters that a CI machine can run: what the engine's pipeline offers."""
    return sorted(
        name for name, preset in artgen_preset.find_presets().items() if not isinstance(preset, Exception) and _is_local(preset)
    )


def why_not_offered(app_root, name):
    """Why a preset name cannot be an option of the pipeline, for the sentence of a check."""
    preset = artgen_preset.find_presets(app_root).get(name)
    if preset is None:
        return "does not exist"
    if isinstance(preset, Exception):
        return "is broken"
    if preset.source != artgen_preset.SOURCE_APP:
        return "is only a starter of the engine, not a preset of the app"
    return None if _is_local(preset) else "is paid, and a paid provider cannot run from the CI"


def _quote(text):
    # A JSON string is a TOML basic string
    return json.dumps(text)


def _array(values):
    return "[" + ", ".join(_quote(value) for value in values) + "]"


def count_value(text):
    """The number of a count as the pipeline and `--count` carry it, plain text. A ValueError continues the sentence after the name
    of what holds it ("must be ...")."""
    if not isinstance(text, str) or not COUNT_TEXT.fullmatch(text):
        raise ValueError(f"must be a whole number from {MIN_COUNT} to {MAX_CI_COUNT}, not {text!r}")
    value = int(text)
    if not MIN_COUNT <= value <= MAX_CI_COUNT:
        raise ValueError(f"must be from {MIN_COUNT} to {MAX_CI_COUNT}, not {value}")
    return value


def add_item(items, seen, name, preset, text):
    """Appends an object to the list of a run under the rules every such list is held to; `seen` holds the names taken, without case
    (a file system may not tell them apart). A ValueError says what is wrong."""
    if name.casefold() in seen:
        raise ValueError(f"the object '{name}' is listed twice")
    if len(text) > MAX_FILE_SUBJECT:
        raise ValueError(f"the text of '{name}' is {len(text)} characters, at most {MAX_FILE_SUBJECT}")
    seen.add(name.casefold())
    items.append(Item(name, preset, text))


def _tag_problem(tag):
    return None if isinstance(tag, str) and TODO_TAG.fullmatch(tag) else f"the todo tag must be 1 to 40 of a-z 0-9 - and start with a letter or a digit, not {tag!r}"


def _toml(artifact):
    """An entry of `artifacts` as the file writes it: a path, or a table of one."""
    if isinstance(artifact, str):
        return _quote(artifact)
    return "{ " + ", ".join(f"{key} = {_quote(value)}" for key, value in artifact.items()) + " }"


def _job_lines(base, title, own, step, artifacts):
    """The jobs of a pipeline of this module: `generate` on the machine with ComfyUI and Blender, then the gate `pick`. `own` are the
    lines of `generate` that the pipelines differ in."""
    declared = ", ".join(f"{name} = {_toml(artifact)}" for name, artifact in artifacts.items())
    return [
        f"[{base}.jobs.generate]",
        f"title = {_quote(title)}",
        f"runs-on = {_array([MACHINE_LABEL])}",
        f"timeout-minutes = {TIMEOUT_MINUTES}",
        *own,
        f"steps = [{_quote(step)}]",
        f"artifacts = {{ {declared} }}",
        "",
        f"[{base}.jobs.pick]",
        'title = "Pick the good ones"',
        'needs = ["generate"]',
        f"gate = {_quote(GATE_TEXT)}",
        "",
    ]


def _head_lines(base, title):
    return [
        f"[{base}]",
        f"title = {_quote(title)}",
        'priority = "low"',
        f"pictures-days = {PICTURES_DAYS}",
        "",
    ]


def _param_lines(base, name, title, default, *extra):
    return [f"[{base}.params.{name}]", f"title = {_quote(title)}", f"default = {_quote(default)}", *extra, ""]


def _todo_subject_lines(base, tag):
    return _param_lines(base, "subject", f"Subject (free text, or an open entry of the area {TODO_AREA} with the tag {tag})", "",
                        f"todo = {{ area = {_quote(TODO_AREA)}, tag = {_quote(tag)} }}")


def _count_lines(base):
    return _param_lines(base, "count", f"How many of each ({COUNT_OPTIONS[0]} to {COUNT_OPTIONS[-1]})", DEFAULT_COUNT,
                        f"options = {_array(COUNT_OPTIONS)}")


def _folder_lines(base, title, engine_dir):
    """The pipeline that hands on the models of a folder of the machine's inbox (ci_folder.py)."""
    return [
        *_head_lines(base, f"{title}: pictures of the 3D models of a folder of the inbox, pick the good ones"),
        f"[{base}.params.folder]",
        'title = "Folder (its name in the inbox of the model store on the machine)"',
        'default = ""',
        "",
        *_job_lines(base, "Make the pictures and the scene", [f"env = {{ {FOLDER_ENV} = {_quote(FOLDER_PARAM)} }}"],
                    f"${{python}} {engine_dir}/{FOLDER_SCRIPT} --app-root .", MODEL_ARTIFACTS),
    ]


def block(app_root, engine_dir=DEFAULT_ENGINE_DIR, pipeline=DEFAULT_PIPELINE, title=None, todo_tag=None):
    """The TOML of the pipeline `pipeline` for the app at `app_root`: one preset option per local preset of the app. With
    `todo_tag` the subject is a todo param of the area TODO_AREA and that tag, read from its file (the module docstring). An app
    with a model preset gets the scene and the models as artifacts too, and the pipeline of a folder of the inbox after it."""
    if not PIPELINE_NAME.match(pipeline):
        raise PipelineError(f"the pipeline name must be 1 or more of A-Z a-z 0-9 _ -, not {pipeline!r}")
    if todo_tag is not None and (problem := _tag_problem(todo_tag)):
        raise PipelineError(problem)
    presets = local_presets(app_root)
    if not presets:
        raise PipelineError("the app has no ComfyUI preset of its own in artgen/presets/: a pipeline needs one to offer")
    title = title or Path(app_root).resolve().name
    base = f"pipelines.{pipeline}"
    step = f"${{python}} {engine_dir}/{SCRIPT} --app-root . --preset ${{params.preset}} --count ${{params.count}}"
    if todo_tag is None:
        subject_lines = _param_lines(base, "subject", "Subject (free text: what to draw or to sound)", "")
        job_subject = [f"env = {{ {SUBJECT_ENV} = {_quote(SUBJECT_PARAM)} }}"]
    else:
        subject_lines = _todo_subject_lines(base, todo_tag)
        job_subject = []
        step = f"{step} {SUBJECT_FILE_ARGS}"
    models = bool(model_presets(app_root))
    made = "art, sounds or 3D models" if models else "art or sounds"
    lines = [
        *_head_lines(base, f"{title}: generate {made} on the GPU, pick the good ones"),
        *_param_lines(base, "preset", "Preset (the app's ComfyUI presets)", presets[0], f"options = {_array(presets)}"),
        *subject_lines,
        *_count_lines(base),
        *_job_lines(base, "Generate on ComfyUI", job_subject, step, MODEL_ARTIFACTS if models else {"art": ARTIFACT}),
    ]
    if models:
        lines += _folder_lines(f"{base}{FOLDER_PIPELINE_SUFFIX}", title, engine_dir)
    return "\n".join(lines)


def _pack_lines(base):
    """The job after the gate. It runs on the machine with ComfyUI too: the models of marked pictures are in that machine's
    store."""
    return [
        f"[{base}.jobs.pack]",
        'title = "Pack the picks into one zip"',
        f"runs-on = {_array([MACHINE_LABEL])}",
        f"timeout-minutes = {PACK_TIMEOUT_MINUTES}",
        'needs = ["pick"]',
        f"steps = [{_quote(f'${{python}} {PACK_SCRIPT} --run ${{run}}')}]",
        f"artifacts = {{ picked = {_quote(CI_PICKED)} }}",
        "",
    ]


def engine_block():
    """The TOML of the engine's own pipeline `artgen`: the engine's starters on the page, the project's name as a param, the
    subject always a todo param. It runs in the engine's own checkout, so the scripts have no engine folder before them."""
    base = f"pipelines.{DEFAULT_PIPELINE}"
    presets = engine_presets()
    step = (f"${{python}} {SCRIPT} --app-root . --any-app --preset ${{params.preset}} --count ${{params.count}} "
            f"{SUBJECT_FILE_ARGS}")
    lines = [
        *_head_lines(base, "Generate art, sounds or 3D models for any project on the GPU, pick the good ones"),
        *_param_lines(base, "app", "Project the order is for (its name: A-Z a-z 0-9 _ -)", ""),
        *_param_lines(base, "preset", "Preset (the engine's starters)", ENGINE_PRESET, f"options = {_array(presets)}"),
        *_todo_subject_lines(base, ENGINE_TAG),
        *_count_lines(base),
        *_job_lines(base, "Generate on ComfyUI", [f"env = {{ {APP_ENV} = {_quote(APP_PARAM)} }}"], step, MODEL_ARTIFACTS),
        *_pack_lines(base),
    ]
    return "\n".join(lines)


def _table(parent, key):
    value = parent.get(key) if isinstance(parent, dict) else None
    return value if isinstance(value, dict) else None


def _check_preset_param(param, app_root, key, problems):
    options = param.get("options")
    if not isinstance(options, list) or not all(isinstance(option, str) for option in options):
        problems.append(f"{key}.options: must be a list of the app's preset names")
        return
    local = set(local_presets(app_root))
    for name in sorted(local - set(options)):
        problems.append(f"{key}.options: the app's preset '{name}' is missing (run `artgen.py pipeline` for the block)")
    for name in options:
        reason = why_not_offered(app_root, name)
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
        try:
            count_value(option)
        except ValueError:
            problems.append(f"{key}.options: {option!r} is not a whole number from {MIN_COUNT} to {MAX_CI_COUNT}")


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


def _check_machine(job, key, problems):
    if MACHINE_LABEL not in (job.get("runs-on") if isinstance(job.get("runs-on"), list) else []):
        problems.append(f"{key}.runs-on: must hold \"{MACHINE_LABEL}\", the machine with ComfyUI")
    if type(job.get("timeout-minutes")) is not int:
        problems.append(f"{key}.timeout-minutes: missing (a run must end)")
    if "long-run" in job:
        problems.append(f"{key}.long-run: a generation is a job of the CI, not a long run")


def _check_artifacts(job, key, models, problems):
    """`models`: the job hands on 3D models, so each of MODEL_ARTIFACTS under its name and nothing else; without, the images under
    any name."""
    artifacts = _table(job, "artifacts")
    if not artifacts:
        problems.append(f"{key}.artifacts: missing, the images are not handed on")
    elif not models:
        for name, artifact in artifacts.items():
            if artifact != ARTIFACT:
                problems.append(f"{key}.artifacts.{name}: must be {_toml(ARTIFACT)}")
    else:
        for name, artifact in MODEL_ARTIFACTS.items():
            if name not in artifacts:
                problems.append(f"{key}.artifacts.{name}: missing, must be {_toml(artifact)}")
            elif artifacts[name] != artifact:
                problems.append(f"{key}.artifacts.{name}: must be {_toml(artifact)}")
        for name in artifacts:
            if name not in MODEL_ARTIFACTS:
                problems.append(f"{key}.artifacts.{name}: is not one of {', '.join(MODEL_ARTIFACTS)}")


def _check_generate(job, key, engine_dir, models, problems, todo=False):
    _check_machine(job, key, problems)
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
    _check_artifacts(job, key, models, problems)


def _check_folder_steps(job, key, problems):
    steps = job.get("steps", [])
    if not isinstance(steps, list) or not all(isinstance(step, str) for step in steps):
        problems.append(f"{key}.steps: must be a list of commands")
        return []
    for step in steps:
        for name in PARAM_USE.findall(step):
            why = f"it goes through env.{FOLDER_ENV}" if name == "folder" else "this pipeline has no parameter for a command"
            problems.append(f"{key}.steps: ${{params.{name}}} is spliced into a command ({step!r}): {why}")
    return steps


def _check_folder_generate(job, key, engine_dir, problems):
    _check_machine(job, key, problems)
    if _table(job, "env") is None or job["env"].get(FOLDER_ENV) != FOLDER_PARAM:
        problems.append(f"{key}.env.{FOLDER_ENV}: must be exactly \"{FOLDER_PARAM}\"")
    script = f"{engine_dir}/{FOLDER_SCRIPT}"
    if not any(script in step for step in _check_folder_steps(job, key, problems)):
        problems.append(f"{key}.steps: no step runs {script}")
    _check_artifacts(job, key, True, problems)


def _check_gate(job, key, problems):
    if job.get("needs") != ["generate"]:
        problems.append(f"{key}.needs: must be [\"generate\"]")
    if not isinstance(job.get("gate"), str) or not job["gate"].strip():
        problems.append(f"{key}.gate: missing, nobody picks")


def _check_jobs(node, base, generate, check_steps, problems):
    """The jobs of a pipeline: `generate(job, key)` holds the job of that name, `pick` is the gate, and `check_steps(job, key)` holds
    the commands of every other job and of `pick`."""
    jobs = _table(node, "jobs") or {}
    for name in ("generate", "pick"):
        key = f"{base}.jobs.{name}"
        job = _table(jobs, name)
        if job is None:
            problems.append(f"{key}: missing")
        elif name == "generate":
            generate(job, key)
        else:
            _check_gate(job, key, problems)
            check_steps(job, key)
    for name, job in jobs.items():
        if name not in ("generate", "pick") and isinstance(job, dict):
            check_steps(job, f"{base}.jobs.{name}")


def _check_folder_pipeline(node, base, engine_dir, problems):
    if _table(_table(node, "params") or {}, "folder") is None:
        problems.append(f"{base}.params.folder: missing")
    _check_jobs(node, base, lambda job, key: _check_folder_generate(job, key, engine_dir, problems),
                lambda job, key: _check_folder_steps(job, key, problems), problems)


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
    if problem := _tag_problem(tag):
        problems.append(f"{key}.todo.tag: {problem}")
    elif todo_tag is not None and tag != todo_tag:
        problems.append(f"{key}.todo.tag: is {tag!r}, the pipeline must read the tag {todo_tag!r}")
    return True


def _document(pipelines_file):
    """The parsed file as `(document, None)`, else `(None, problem)`."""
    import tomllib

    path = Path(pipelines_file)
    try:
        return tomllib.loads(path.read_text(encoding="utf-8")), None
    except OSError as error:
        return None, f"{path}: cannot be read: {error}"
    except tomllib.TOMLDecodeError as error:
        return None, f"{path}: is not TOML: {error}"


def _differences(expected, actual, key, problems):
    if isinstance(expected, dict) and isinstance(actual, dict):
        for name, value in expected.items():
            if name not in actual:
                problems.append(f"{key}.{name}: missing, must be {json.dumps(value)}")
            else:
                _differences(value, actual[name], f"{key}.{name}", problems)
        problems.extend(f"{key}.{name}: is not in the engine's block" for name in actual if name not in expected)
    elif type(expected) is not type(actual) or expected != actual:
        problems.append(f"{key}: must be {json.dumps(expected)} (`artgen.py pipeline --engine` prints the block)")


def check_engine(pipelines_file):
    """What of the file's pipeline `artgen` differs from `engine_block()` (comments and layout aside), one sentence each, naming its
    key; an empty list when it holds."""
    import tomllib

    document, problem = _document(pipelines_file)
    if problem:
        return [problem]
    base = f"pipelines.{DEFAULT_PIPELINE}"
    node = _table(_table(document, "pipelines"), DEFAULT_PIPELINE)
    if node is None:
        return [f"{base}: missing in {Path(pipelines_file)}"]
    problems = []
    _differences(tomllib.loads(engine_block())["pipelines"][DEFAULT_PIPELINE], node, base, problems)
    return problems


def check(pipelines_file, app_root, engine_dir=DEFAULT_ENGINE_DIR, pipeline=DEFAULT_PIPELINE, todo_tag=None):
    """What of the file's pipeline `pipeline` does not fit the app's presets and the script, one sentence each, naming its key; an
    empty list when it holds. `engine_dir` is where the app's steps find the script. The form is the file's own (a `todo` on the
    param `subject` or none); `todo_tag` also demands the todo form with exactly that tag. The pipeline of a folder of the inbox
    beside it is held too when the file has it, and is not demanded."""
    if todo_tag is not None and (problem := _tag_problem(todo_tag)):
        return [problem]

    document, problem = _document(pipelines_file)
    if problem:
        return [problem]
    base = f"pipelines.{pipeline}"
    node = _table(_table(document, "pipelines"), pipeline)
    if node is None:
        return [f"{base}: missing in {Path(pipelines_file)}"]
    problems = []
    params = _table(node, "params") or {}
    models = bool(model_presets(app_root))
    for name in ("preset", "count", "subject"):
        if _table(params, name) is None:
            problems.append(f"{base}.params.{name}: missing")
    if _table(params, "preset"):
        _check_preset_param(params["preset"], app_root, f"{base}.params.preset", problems)
    if _table(params, "count"):
        _check_count_param(params["count"], f"{base}.params.count", problems)
    todo = _check_subject_param(params["subject"], f"{base}.params.subject", todo_tag, problems) if _table(params, "subject") else False
    _check_jobs(node, base, lambda job, key: _check_generate(job, key, engine_dir, models, problems, todo),
                lambda job, key: _check_steps(job, key, problems, todo), problems)
    folder = f"{pipeline}{FOLDER_PIPELINE_SUFFIX}"
    folder_node = _table(_table(document, "pipelines"), folder)
    if folder_node is not None:
        _check_folder_pipeline(folder_node, f"pipelines.{folder}", engine_dir, problems)
    return problems
