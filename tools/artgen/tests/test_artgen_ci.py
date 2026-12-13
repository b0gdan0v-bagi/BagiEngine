"""artgen_ci.py and `artgen.py pipeline`: the block of a game's pipelines.toml and the check of it against the game's presets."""

import json
import shlex
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen  # noqa: E402
import artgen_ci  # noqa: E402
import ci_generate  # noqa: E402

pytestmark = pytest.mark.skipif(sys.version_info < (3, 11), reason="reading pipelines.toml needs Python 3.11 (tomllib)")

IMAGE = {"preset": 1, "workflow": "sdxl_basic", "prompt": "{subject}", "size": [64, 64]}
SOUND = {"preset": 1, "workflow": "sao_sfx", "prompt": "{subject}", "params": {"duration": 1.0}}
PAID = {"preset": 1, "provider": "gemini", "prompt": "{subject}"}


def write_preset(root, name, data):
    folder = root / "artgen" / "presets"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / f"{name}.json").write_text(data if isinstance(data, str) else json.dumps(data), encoding="utf-8")


@pytest.fixture
def game(tmp_path):
    root = tmp_path / "chess"
    write_preset(root, "b", IMAGE)
    write_preset(root, "a", IMAGE)
    write_preset(root, "sound", SOUND)
    write_preset(root, "gem", PAID)
    write_preset(root, "bad", "{ not json")
    return root


@pytest.fixture
def block(game):
    return artgen_ci.block(game)


@pytest.fixture
def todo_block(game):
    return artgen_ci.block(game, todo_tag="chess")


def tomllib():
    import tomllib

    return tomllib


def write_block(tmp_path, text):
    path = tmp_path / "pipelines.toml"
    path.write_text(text, encoding="utf-8")
    return path


def problems_of(game, tmp_path, text, **kwargs):
    return artgen_ci.check(write_block(tmp_path, text), game, **kwargs)


def edited(block, old, new):
    assert old in block, old
    return block.replace(old, new)


def test_the_block_offers_exactly_the_local_presets_of_the_game(game, block):
    pipeline = tomllib().loads(block)["pipelines"]["artgen"]
    assert pipeline["params"]["preset"]["options"] == ["a", "b", "sound"]
    assert pipeline["params"]["preset"]["default"] == "a"
    assert pipeline["params"]["count"] == {"title": "How many of each (1 to 64)", "default": "4", "options": ["1", "2", "4", "8", "16", "32", "64"]}
    assert pipeline["params"]["subject"]["default"] == ""
    assert pipeline["title"].startswith("chess: ")
    generate = pipeline["jobs"]["generate"]
    assert generate["steps"] == ["${python} engine/tools/artgen/ci_generate.py --game-root . --preset ${params.preset} --count ${params.count}"]
    assert generate["env"] == {"ARTGEN_SUBJECT": "${params.subject}"}
    assert generate["artifacts"] == {"art": {"path": "artgen/out/ci", "kind": "images"}}
    assert pipeline["jobs"]["pick"]["needs"] == ["generate"]
    assert artgen_ci.check(write_block(game.parent, block), game) == []


def test_the_block_takes_the_title_the_engine_dir_and_the_name(game, tmp_path):
    text = artgen_ci.block(game, engine_dir="vendor/bagi", pipeline="art", title="Chess")
    pipeline = tomllib().loads(text)["pipelines"]["art"]
    assert pipeline["title"].startswith("Chess: ")
    assert "vendor/bagi/tools/artgen/ci_generate.py" in pipeline["jobs"]["generate"]["steps"][0]
    assert artgen_ci.check(write_block(tmp_path, text), game, engine_dir="vendor/bagi", pipeline="art") == []
    assert any("engine/tools/artgen/ci_generate.py" in p for p in artgen_ci.check(write_block(tmp_path, text), game, pipeline="art"))


def test_a_game_with_no_local_preset_of_its_own_has_no_block(tmp_path):
    root = tmp_path / "empty"
    write_preset(root, "gem", PAID)
    with pytest.raises(artgen_ci.PipelineError, match="no ComfyUI preset of its own"):
        artgen_ci.block(root)
    with pytest.raises(artgen_ci.PipelineError, match="no ComfyUI preset of its own"):
        artgen_ci.block(tmp_path / "nothing")


def test_a_pipeline_name_that_is_no_toml_key_is_refused(game):
    with pytest.raises(artgen_ci.PipelineError, match="pipeline name"):
        artgen_ci.block(game, pipeline='a"b')


# Each rule alone: the edit that breaks it, and the key the sentence names
BREAKS = [
    ("options = [\"a\", \"b\", \"sound\"]", "options = [\"a\", \"b\"]", "params.preset.options: the game's preset 'sound' is missing"),
    ("options = [\"a\", \"b\", \"sound\"]", "options = [\"a\", \"b\", \"sound\", \"ghost\"]", "params.preset.options: 'ghost' does not exist"),
    ("options = [\"a\", \"b\", \"sound\"]", "options = [\"a\", \"b\", \"sound\", \"bad\"]", "params.preset.options: 'bad' is broken"),
    ("options = [\"a\", \"b\", \"sound\"]", "options = [\"a\", \"b\", \"sound\", \"gem\"]", "params.preset.options: 'gem' is paid"),
    ("options = [\"a\", \"b\", \"sound\"]", "options = [\"a\", \"b\", \"sound\", \"sprite\"]", "params.preset.options: 'sprite' is only a starter"),
    ("default = \"a\"", "default = \"zzz\"", "params.preset.default"),
    ("options = [\"1\", \"2\", \"4\", \"8\", \"16\", \"32\", \"64\"]", "options = [\"1\", \"65\"]", "params.count.options: '65'"),
    ("options = [\"1\", \"2\", \"4\", \"8\", \"16\", \"32\", \"64\"]", "options = [\"1\", \"0\"]", "params.count.options: '0'"),
    ("options = [\"1\", \"2\", \"4\", \"8\", \"16\", \"32\", \"64\"]", "options = [\"4; x\"]", "params.count.options: '4; x'"),
    ("runs-on = [\"comfyui\"]", "runs-on = [\"windows\"]", "jobs.generate.runs-on"),
    ("timeout-minutes = 240\n", "", "jobs.generate.timeout-minutes"),
    ("env = { ARTGEN_SUBJECT = \"${params.subject}\" }", "env = { ARTGEN_SUBJECT = \"a rook\" }", "jobs.generate.env.ARTGEN_SUBJECT"),
    ("env = { ARTGEN_SUBJECT = \"${params.subject}\" }\n", "", "jobs.generate.env.ARTGEN_SUBJECT"),
    ("--count ${params.count}\"]", "--count ${params.count} --subject ${params.subject}\"]", "jobs.generate.steps: ${params.subject} is spliced"),
    ("--count ${params.count}\"]", "--count ${params.count} --x ${params.other}\"]", "jobs.generate.steps: ${params.other}"),
    ("engine/tools/artgen/ci_generate.py", "engine/tools/artgen/other.py", "jobs.generate.steps: no step runs"),
    ("path = \"artgen/out/ci\"", "path = \"artgen/out\"", "jobs.generate.artifacts.art"),
    ("kind = \"images\"", "kind = \"files\"", "jobs.generate.artifacts.art"),
    ("artifacts = { art = { path = \"artgen/out/ci\", kind = \"images\" } }\n", "", "jobs.generate.artifacts: missing"),
    ("artifacts = { art", "long-run = { tool = \"x\" }\nartifacts = { art", "jobs.generate.long-run"),
    ("needs = [\"generate\"]", "needs = []", "jobs.pick.needs"),
    ("gate = \"Mark the good ones. Approve ends the picking.\"", "title2 = \"x\"", "jobs.pick.gate"),
    ("[pipelines.artgen.params.subject]", "[pipelines.artgen.params.other]", "params.subject: missing"),
    ("[pipelines.artgen.params.count]", "[pipelines.artgen.params.counts]", "params.count: missing"),
    ("[pipelines.artgen.params.preset]", "[pipelines.artgen.params.presets]", "params.preset: missing"),
    ("[pipelines.artgen.jobs.pick]", "[pipelines.artgen.jobs.choose]", "jobs.pick: missing"),
]


@pytest.mark.parametrize("old,new,sentence", BREAKS, ids=[sentence[:60] for _, _, sentence in BREAKS])
def test_each_rule_fails_alone_and_names_its_key(game, block, tmp_path, old, new, sentence):
    problems = problems_of(game, tmp_path, edited(block, old, new))
    assert any(sentence in problem and problem.startswith("pipelines.artgen.") for problem in problems), problems
    assert len(problems) <= 2  # one rule, not a cascade (a missing option is also a default that may not be one)


def test_a_spliced_parameter_in_the_pick_job_is_a_problem_too(game, block, tmp_path):
    text = edited(block, 'gate = "Mark', 'steps = ["x ${params.subject}"]\ngate = "Mark')
    assert any("jobs.pick.steps: ${params.subject} is spliced" in p for p in problems_of(game, tmp_path, text))


def test_a_preset_added_after_the_block_was_written_fails_the_options(game, block, tmp_path):
    path = write_block(tmp_path, block)
    assert artgen_ci.check(path, game) == []
    write_preset(game, "c", IMAGE)
    assert any("the game's preset 'c' is missing" in p for p in artgen_ci.check(path, game))
    (game / "artgen" / "presets" / "c.json").unlink()
    (game / "artgen" / "presets" / "a.json").unlink()
    assert any("'a' does not exist" in p for p in artgen_ci.check(path, game))


def test_the_file_or_the_pipeline_missing(game, block, tmp_path):
    assert "cannot be read" in artgen_ci.check(tmp_path / "none.toml", game)[0]
    assert "is not TOML" in problems_of(game, tmp_path, "[[[")[0]
    assert problems_of(game, tmp_path, 'version = 1\n') == ["pipelines.artgen: missing in " + str(tmp_path / "pipelines.toml")]
    assert problems_of(game, tmp_path, block, pipeline="other")[0].startswith("pipelines.other: missing")


# --- the todo form


def test_the_todo_block_reads_the_subject_from_its_file(game, block, todo_block):
    pipeline = tomllib().loads(todo_block)["pipelines"]["artgen"]
    env_form = tomllib().loads(block)["pipelines"]["artgen"]
    subject = pipeline["params"]["subject"]
    assert subject["todo"] == {"area": "artgen", "tag": "chess"}
    assert subject["default"] == "" and "area artgen with the tag chess" in subject["title"]
    generate = pipeline["jobs"]["generate"]
    assert "env" not in generate
    assert generate["steps"] == [env_form["jobs"]["generate"]["steps"][0] + " --subject-file ${params.subject.file}"]
    for name in ("preset", "count"):
        assert pipeline["params"][name] == env_form["params"][name]
    assert {key: value for key, value in generate.items() if key not in ("env", "steps")} == {
        key: value for key, value in env_form["jobs"]["generate"].items() if key not in ("env", "steps")}
    assert pipeline["jobs"]["pick"] == env_form["jobs"]["pick"]


def test_a_block_without_a_tag_has_no_todo_in_it(block):
    assert "todo" not in block and "subject-file" not in block


def test_the_check_holds_the_todo_block_with_and_without_the_tag(game, todo_block, tmp_path):
    assert problems_of(game, tmp_path, todo_block) == []
    assert problems_of(game, tmp_path, todo_block, todo_tag="chess") == []


@pytest.mark.parametrize("tag", ["Match3", "a b", 'x"y', "", "x" * 41, "-x", "x_y"])
def test_a_bad_tag_is_refused_by_the_block_and_the_check(game, tmp_path, block, tag):
    with pytest.raises(artgen_ci.PipelineError, match="todo tag"):
        artgen_ci.block(game, todo_tag=tag)
    assert any("todo tag" in problem for problem in problems_of(game, tmp_path, block, todo_tag=tag))


def test_the_longest_and_the_shortest_tag_are_taken(game):
    for tag in ("x", "0", "x" * 40, "a-b-1"):
        assert f'tag = "{tag}"' in artgen_ci.block(game, todo_tag=tag)


# The edit that breaks one rule of the todo form, the key the sentence names and the tag demanded (or None)
TODO_STEP = "--count ${params.count} --subject-file ${params.subject.file}\"]"
TODO_BREAKS = [
    ('area = "artgen"', 'area = "chess"', None, "params.subject.todo.area"),
    ('tag = "chess"', 'tag = "Chess"', None, "params.subject.todo.tag"),
    ('tag = "chess"', 'tag = ""', None, "params.subject.todo.tag"),
    ("todo = { area", "todo = 3 # { area", None, "params.subject.todo: must be a table"),
    ('tag = "chess"', 'tag = "chess2"', "chess", "params.subject.todo.tag: is 'chess2'"),
    ("steps = [", 'env = { ARTGEN_SUBJECT = "${params.subject}" }\nsteps = [', None, "jobs.generate.env.ARTGEN_SUBJECT: must be absent"),
    (" --subject-file ${params.subject.file}", "", None, "jobs.generate.steps: no step has `--subject-file ${params.subject.file}`"),
    (TODO_STEP, "--count ${params.count} --subject-file ${params.subject.file} --x ${params.subject}\"]", None, "jobs.generate.steps: ${params.subject} is spliced"),
    ('gate = "Mark', 'steps = ["x ${params.subject.file}"]\ngate = "Mark', None, "jobs.pick.steps: ${params.subject.file} is named outside the generate job"),
    ('[pipelines.artgen.jobs.pick]', '[pipelines.artgen.jobs.copy]\nsteps = ["x ${params.subject.file}"]\n[pipelines.artgen.jobs.pick]', None,
     "jobs.copy.steps: ${params.subject.file} is named outside the generate job"),
]


@pytest.mark.parametrize("old,new,tag,sentence", TODO_BREAKS, ids=[row[3][:60] for row in TODO_BREAKS])
def test_each_rule_of_the_todo_form_fails_alone_and_names_its_key(game, todo_block, tmp_path, old, new, tag, sentence):
    problems = problems_of(game, tmp_path, edited(todo_block, old, new), todo_tag=tag)
    assert any(sentence in problem and problem.startswith("pipelines.artgen.") for problem in problems), problems
    assert len(problems) <= 2


def test_the_todo_param_without_todo_loses_its_form(game, todo_block, tmp_path):
    problems = problems_of(game, tmp_path, edited(todo_block, 'todo = { area = "artgen", tag = "chess" }\n', ""))
    assert any("jobs.generate.steps: ${params.subject.file} needs `todo`" in problem for problem in problems) and len(problems) <= 2


def test_the_file_of_the_subject_in_the_env_form_is_a_problem(game, block, tmp_path):
    problems = problems_of(game, tmp_path, edited(block, "--count ${params.count}\"]", "--count ${params.count} --subject-file ${params.subject.file}\"]"))
    assert problems and all("needs `todo` on params.subject" in problem for problem in problems) and len(problems) == 1


def test_a_demanded_tag_wants_the_todo_form(game, block, tmp_path):
    problems = problems_of(game, tmp_path, block, todo_tag="chess")
    assert problems == [f"pipelines.artgen.params.subject.todo: missing, the pipeline must read todo entries of the tag 'chess' "
                        f"(`artgen.py pipeline --todo-tag chess` prints it)"]


def test_the_generate_step_of_the_todo_block_runs_the_script_with_the_file(game, todo_block, tmp_path, monkeypatch):
    monkeypatch.delenv(ci_generate.SUBJECT_ENV, raising=False)
    step = tomllib().loads(todo_block)["pipelines"]["artgen"]["jobs"]["generate"]["steps"][0]
    subject_file = tmp_path / "entry.txt"
    subject_file.write_text("Белый конь\n\nс гривой", encoding="utf-8")
    for name, value in (("${python}", "python"), ("${params.preset}", "a"), ("${params.count}", "1"), ("${params.subject.file}", str(subject_file))):
        step = step.replace(name, shlex.quote(value))
    words = shlex.split(step)
    words[words.index("--game-root") + 1] = str(game)
    assert words[:2] == ["python", f"engine/{artgen_ci.SCRIPT}"]
    assert ci_generate.main([*words[2:], "--generator", "fake", "--seed", "1"]) == ci_generate.EXIT_OK
    provenance = json.loads(next((game / "artgen" / "out" / "ci").glob("*.artgen.json")).read_text(encoding="utf-8"))
    assert provenance["subject"] == "Белый конь с гривой"


# --- the command line


def test_the_cli_prints_the_block_and_checks_a_file(game, block, tmp_path, capsys):
    assert artgen.main(["pipeline", "--game-root", str(game), "--title", "Chess"]) == artgen.EXIT_OK
    printed = capsys.readouterr().out
    assert printed == artgen_ci.block(game, title="Chess")
    path = write_block(tmp_path, printed)
    assert artgen.main(["pipeline", "--game-root", str(game), "--check", str(path)]) == artgen.EXIT_OK
    assert capsys.readouterr().out == "ok\n"
    path.write_text(printed.replace('"b", ', "").replace("timeout-minutes = 240\n", ""), encoding="utf-8")
    assert artgen.main(["pipeline", "--game-root", str(game), "--check", str(path)]) == artgen.EXIT_FAILED
    lines = capsys.readouterr().out.splitlines()
    assert any("params.preset.options" in line for line in lines) and any("timeout-minutes" in line for line in lines)


def test_the_cli_refuses_a_game_with_nothing_to_offer(tmp_path, capsys):
    assert artgen.main(["pipeline", "--game-root", str(tmp_path / "none")]) == artgen.EXIT_FAILED
    assert "no ComfyUI preset of its own" in capsys.readouterr().err


def test_the_check_is_skipped_below_python_311(game, block, tmp_path, capsys, monkeypatch):
    path = write_block(tmp_path, block)
    monkeypatch.setattr(sys, "version_info", (3, 10, 0))
    assert artgen.main(["pipeline", "--game-root", str(game), "--check", str(path)]) == artgen.EXIT_SKIPPED
    assert capsys.readouterr().out.strip() == "skipped: reading pipelines.toml needs Python 3.11"


def test_the_cli_prints_and_checks_the_todo_form(game, tmp_path, capsys):
    assert artgen.main(["pipeline", "--game-root", str(game), "--title", "Chess", "--todo-tag", "chess"]) == artgen.EXIT_OK
    printed = capsys.readouterr().out
    assert printed == artgen_ci.block(game, title="Chess", todo_tag="chess")
    path = write_block(tmp_path, printed)
    for extra in ([], ["--todo-tag", "chess"]):
        assert artgen.main(["pipeline", "--game-root", str(game), "--check", str(path), *extra]) == artgen.EXIT_OK
        assert capsys.readouterr().out == "ok\n"
    assert artgen.main(["pipeline", "--game-root", str(game), "--check", str(path), "--todo-tag", "other"]) == artgen.EXIT_FAILED
    assert "todo.tag" in capsys.readouterr().out
    env_path = write_block(tmp_path, artgen_ci.block(game))
    assert artgen.main(["pipeline", "--game-root", str(game), "--check", str(env_path), "--todo-tag", "chess"]) == artgen.EXIT_FAILED
    assert "params.subject.todo: missing" in capsys.readouterr().out


def test_the_cli_refuses_a_bad_tag_and_prints_nothing(game, capsys):
    assert artgen.main(["pipeline", "--game-root", str(game), "--todo-tag", "Match3"]) == artgen.EXIT_FAILED
    captured = capsys.readouterr()
    assert captured.out == "" and "todo tag" in captured.err
