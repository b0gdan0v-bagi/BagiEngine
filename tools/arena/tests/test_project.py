"""The rules block, the adapter contract and one portion from the call to its cells."""

import math
import subprocess
from pathlib import Path

import pytest

import arena_api
import arena_project
from arena_api import ArenaError, Call, Cell, Cells, Entry


def test_the_rules_block_names_the_project(game, tmp_path):
    project = arena_project.load_project(game.root)
    assert (project.app, project.root) == ("invented", game.root.resolve())
    assert project.adapter == project.root / "lab" / "adapter.py"
    assert project.tasks == project.root / "lab" / "tasks"
    assert project.schema == project.root / "lab" / "task.schema.json"
    assert project.run_tool == tuple(game.block["runTool"])
    assert project.seed_ranges is None
    assert (project.seed_limit, project.scale_shift) == (arena_project.DEFAULT_SEED_LIMIT, arena_project.DEFAULT_SCALE_SHIFT)
    assert project.home == (tmp_path / "home").resolve() / "invented"


def test_the_runs_home_is_the_ci_folders_unless_the_variable_names_another(tmp_path, monkeypatch):
    assert arena_project.arena_home() == (tmp_path / "home").resolve()
    monkeypatch.delenv(arena_project.HOME_ENV)
    assert arena_project.arena_home() == Path.home() / ".bagi-ci" / "arena"


def test_the_optional_keys(game):
    game.block.update(seedRanges="lab/played.json", schema="lab/schema/one.json", seedLimit=5000, scaleShift=2000)
    game.write_rules()
    project = arena_project.load_project(game.root)
    assert project.seed_ranges == project.root / "lab" / "played.json"
    assert project.schema == project.root / "lab" / "schema" / "one.json"
    assert (project.seed_limit, project.scale_shift) == (5000, 2000)


@pytest.mark.parametrize("key", arena_project.REQUIRED_KEYS)
def test_a_missing_key_is_refused_by_name(game, key):
    del game.block[key]
    game.write_rules()
    with pytest.raises(ArenaError, match=f"'{key}' is missing"):
        arena_project.load_project(game.root)


def test_an_unknown_key_is_refused_by_name(game):
    game.block["seedRange"] = "lab/played.json"
    game.write_rules()
    with pytest.raises(ArenaError, match="unknown key 'seedRange'"):
        arena_project.load_project(game.root)


def test_the_key_from_before_the_rename_is_refused_by_name(game):
    game.block["game"] = game.block.pop("app")
    game.write_rules()
    with pytest.raises(ArenaError, match="unknown key 'game'"):
        arena_project.load_project(game.root)


@pytest.mark.parametrize("changes, key", [
    ({"app": "Invented Game"}, "app"),
    ({"adapter": "adapter.py"}, "adapter"),
    ({"adapter": "lab/adapter.txt"}, "adapter"),
    ({"adapter": "../lab/adapter.py"}, "adapter"),
    ({"tasks": "/lab/tasks"}, "tasks"),
    ({"tasks": "lab/../.."}, "tasks"),
    ({"runTool": "python arena.py"}, "runTool"),
    ({"runTool": []}, "runTool"),
    ({"seedRanges": 7}, "seedRanges"),
    ({"schema": ""}, "schema"),
    ({"seedLimit": 0}, "seedLimit"),
    ({"seedLimit": True}, "seedLimit"),
    ({"scaleShift": 1.5}, "scaleShift"),
    ({"seedLimit": 1000, "scaleShift": 501}, "scaleShift"),
])
def test_a_wrong_value_is_refused_by_name(game, changes, key):
    game.block.update(changes)
    game.write_rules()
    with pytest.raises(ArenaError, match=f"'{key}'"):
        arena_project.load_project(game.root)


@pytest.mark.parametrize("text, reason", [
    ("# The arena\n\n```json\n{}\n```\n", "no ```json block"),
    ("## Arena\n\n```json\n{\"game\": }\n```\n", "not JSON"),
    ("## Arena\n\n```json\n[]\n```\n", "must be an object"),
])
def test_a_rules_file_without_a_usable_block(game, text, reason):
    game.write_rules(text)
    with pytest.raises(ArenaError, match=reason):
        arena_project.load_project(game.root)


def test_a_folder_without_a_rules_file(tmp_path):
    with pytest.raises(ArenaError, match="arena-project.md not found"):
        arena_project.load_project(tmp_path)


@pytest.mark.parametrize("code, reason", [
    ("def broken(:", "SyntaxError"),
    ("import a_module_nobody_has", "a_module_nobody_has"),
    ("Arena = None", "no class 'Arena'"),
    ("Arena = arena_api.Arena", "no class 'Arena'"),
    ("del Arena.portion_cells", "portion_cells"),
    ("Arena.portion_cells = 0", "portion_cells"),
    ("Arena.unit = ''", "unit"),
    ("Arena.kinds = lambda self: {'own': object()}", "kinds"),
    ("class Own(arena_api.Kind):\n    ranges = work = run = lambda *a: None\nArena.kinds = lambda self: {'compare': Own()}", "redefines the engine's kind 'compare'"),
    ("class Arena(arena_api.Arena):\n    portion_cells = 1", "abstract"),
])
def test_an_adapter_that_cannot_be_loaded_is_named(game, code, reason):
    game.extend_adapter(code)
    with pytest.raises(ArenaError, match=reason) as error:
        arena_project.load_adapter(game.adapter_file)
    assert "adapter.py" in str(error.value)


def test_a_missing_adapter_is_named(game):
    game.adapter_file.unlink()
    with pytest.raises(ArenaError, match="adapter.py: no such adapter"):
        arena_project.load_adapter(game.adapter_file)


def test_an_adapter_imports_its_neighbours(game):
    (game.adapter_file.parent / "invented_sizes.py").write_text("PORTION = 12\n", encoding="utf-8")
    game.extend_adapter("import invented_sizes\nArena.portion_cells = invented_sizes.PORTION")
    assert arena_project.load_adapter(game.adapter_file).portion_cells == 12


def test_two_adapters_of_one_file_name_are_two_modules(game, tmp_path):
    other = type(game)(tmp_path / "other")
    other.extend_adapter("Arena.portion_cells = 7")
    first = arena_project.load_adapter(game.adapter_file)
    second = arena_project.load_adapter(other.adapter_file)
    assert (first.portion_cells, second.portion_cells) == (40, 7)


def test_a_call_goes_through_the_adapter_and_the_program_to_cells(game):
    project = arena_project.load_project(game.root)
    adapter = arena_project.load_adapter(project.adapter)
    call = Call(participants=("a", "b"), first=100, seeds=30, others="wild", threads=2, fields={"profile": "base", "boost": 1.5}, root=project.root)
    argv = arena_project.program_argv(project.root / adapter.program(), adapter.command(call))
    done = subprocess.run(argv, cwd=call.root, capture_output=True, text=True, encoding="utf-8", timeout=60)
    assert done.returncode == 0, done.stderr
    cells = adapter.read(call, done.stdout)
    cells.check(call.participants)
    first, second = cells
    assert first.paired is None and first.own["tally"].seeds == 30
    assert second.paired.keys() == {"reach", "tally"}
    assert math.isclose(second.paired["tally"].mean, second.own["tally"].mean - first.own["tally"].mean)


def cell(mean=1.0, half=0.5, seeds=10) -> Cell:
    return Cell(mean, half, seeds)


def entries(second_paired=None, **changes) -> Cells:
    """Cells of two participants that answer a call of two, with one field of the second's `paired` cell changed."""
    paired = {"reach": cell(**changes)} if second_paired is None else second_paired
    return Cells([Entry({"reach": cell()}), Entry({"reach": cell()}, paired)])


@pytest.mark.parametrize("cells, field", [
    (Cells([Entry({"reach": cell()})]), "1 entries for 2 participants"),
    (Cells([Entry({"reach": cell()}, {}), Entry({}, {})]), r"cells\[0\].paired"),
    (Cells([Entry({"reach": cell()}), Entry({"reach": cell()})]), r"cells\[1\].paired"),
    (Cells([Entry({"reach": cell()}), {}]), r"cells\[1\] is not an Entry"),
    (Cells([Entry({"reach": 1.0}), Entry({}, {})]), r"cells\[0\].own\['reach'\] is not a Cell"),
    (entries(mean=math.nan), r"cells\[1\].paired\['reach'\].mean"),
    (entries(mean="1"), r"cells\[1\].paired\['reach'\].mean"),
    (entries(half=math.inf), r"cells\[1\].paired\['reach'\].half"),
    (entries(half=-0.1), r"cells\[1\].paired\['reach'\].half"),
    (entries(seeds=-1), r"cells\[1\].paired\['reach'\].seeds"),
    (entries(seeds=2.0), r"cells\[1\].paired\['reach'\].seeds"),
    (entries(second_paired={3: cell()}), r"cells\[1\].paired: a metric name"),
])
def test_cells_that_do_not_answer_the_call_name_the_field(cells, field):
    with pytest.raises(arena_api.ArenaError, match=field):
        cells.check(("a", "b"))


def test_cells_that_answer_the_call_pass():
    entries(seeds=0, half=0.0).check(("a", "b"))
