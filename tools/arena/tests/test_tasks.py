"""Task files: what is refused and why, the game's fields, the kinds and the fingerprint."""

import json
import re
from pathlib import Path

import pytest

import arena_schema
import arena_tasks
from arena_api import ArenaError
from conftest import compare_task

MAIN = {"name": "main", "first": 1000, "seeds": 100, "judged": True}
SIDE = {"name": "side", "first": 5000, "seeds": 40}


def problems_of(game, task, name: str = "task") -> list:
    game.write_task(name, task)
    return arena_tasks.problems(game.catalog(), name)


def verdict(**changes) -> dict:
    return {"player": "b", "metric": "tally", "above": ["main"], **changes}


def test_a_good_task_has_no_problem(game):
    assert problems_of(game, compare_task(**{"$schema": "../task.schema.json"}, description="d", portionCells=6, sleepSeconds=0.5)) == []
    loaded = arena_tasks.load_task(game.catalog(), "task")
    first, second = loaded.ranges
    assert (first.name, first.first, first.seeds, first.judged, first.others, first.fields) == ("main", 1000, 100, True, "calm", {})
    assert (second.judged, second.others) == (False, None)
    assert loaded.kind.work(loaded.data, list(loaded.ranges)) == 2 * 140


@pytest.mark.parametrize("changes, reason", [
    ({"title": None}, "the key 'title' is missing"),
    ({"title": ""}, "title: must have at least 1"),
    ({"kind": None}, "the key 'kind' is missing"),
    ({"kind": "duel"}, 'there is no kind "duel"'),
    ({"kind": ["compare"]}, "there is no kind"),
    ({"speed": 3}, "unknown key 'speed'"),
    ({"portionCells": 0}, "portionCells: 0 is below"),
    ({"portionCells": True}, "portionCells: must be of type integer"),
    ({"players": None}, "the key 'players' is missing"),
    ({"players": ["a"]}, "players: must have at least 2"),
    ({"players": ["a", "a"]}, "players: must not hold an item twice"),
    ({"players": ["a", 2]}, r"players\[1\]: must be of type string"),
    ({"ranges": []}, "ranges: must have at least 1"),
    ({"ranges": [{**MAIN, "step": 1}]}, r"ranges\[0\]: unknown key 'step'"),
    ({"ranges": [{"name": "main", "seeds": 10}]}, r"ranges\[0\]: the key 'first' is missing"),
    ({"ranges": [{**MAIN, "first": -1}]}, r"ranges\[0\].first: -1 is below"),
    ({"ranges": [{**MAIN, "seeds": 1}]}, r"ranges\[0\].seeds: 1 is below"),
    ({"ranges": [{**MAIN, "seeds": 10.0}]}, r"ranges\[0\].seeds: must be of type integer"),
    ({"ranges": [{**MAIN, "judged": 1}]}, r"ranges\[0\].judged: must be of type boolean"),
    ({"ranges": [MAIN, SIDE, {**SIDE, "first": 7000}]}, "two ranges are named 'side'"),
    ({"ranges": [MAIN, {**SIDE, "first": 1099}]}, "'main' and 'side' overlap"),
    ({"ranges": [MAIN, {**SIDE, "first": 999_999_990, "seeds": 11}]}, "range 'side': the seeds .* do not lie within 0 .. 999999999"),
    ({"verdict": {"metric": "tally"}}, "verdict: the key 'player' is missing"),
    ({"verdict": verdict(below=["main"])}, "verdict: unknown key 'below'"),
    ({"verdict": verdict(player="z")}, "'z' is not one of the players"),
    ({"verdict": verdict(player="a")}, "'a' is the first player"),
    ({"verdict": verdict(above=[])}, "would always pass"),
    ({"verdict": verdict(above=["gone"])}, "verdict.above: there is no range 'gone'"),
    ({"verdict": verdict(notBelow=["side"])}, "verdict.notBelow: the range 'side' is not judged"),
    ({"profile": None}, "the key 'profile' is missing"),
    ({"profile": "Base 1"}, "profile: .* does not match"),
    ({"sleepSeconds": -1}, "sleepSeconds: -1 is below"),
    ({"ranges": [{**MAIN, "boost": "much"}]}, r"ranges\[0\].boost: must be of type number"),
])
def test_a_task_is_refused_with_its_reason(game, changes, reason):
    found = problems_of(game, compare_task(**changes))
    assert len(found) == 1 and re.search(reason, found[0]), found


def test_every_reason_is_given_at_once(game):
    found = problems_of(game, compare_task(title=None, players=["a"], speed=1))
    assert len(found) == 3
    found = problems_of(game, compare_task(ranges=[MAIN, {**SIDE, "name": "main", "first": 1000}], verdict=verdict(player="a")))
    assert len(found) == 3, found  # the name, the overlap and the verdict's player


@pytest.mark.parametrize("text, reason", [
    ("{", "cannot be read"),
    ("[]", "a task must be an object"),
    ('{"title": "one", "title": "two"}', "the key 'title' is repeated"),
    ('{"title": "one", "kind": "compare", "sleepSeconds": NaN}', "'NaN' is not a JSON number"),
])
def test_a_file_that_is_no_task(game, text, reason):
    found = problems_of(game, text)
    assert len(found) == 1 and reason in found[0], found


@pytest.mark.parametrize("name, reason", [("nobody", "cannot be read"), ("../task", "is not a task name"), ("a b", "is not a task name")])
def test_a_task_that_cannot_be_named_or_found(game, name, reason):
    found = arena_tasks.problems(game.catalog(), name)
    assert len(found) == 1 and reason in found[0], found


def test_a_program_that_is_not_built_is_a_problem_beside_the_others(game):
    (game.root / "build" / "program.py").unlink()
    assert problems_of(game, compare_task()) == ["the program is not built: build/program.py"]
    assert len(problems_of(game, compare_task(title=None))) == 2


def test_a_game_may_require_and_narrow_the_others_of_a_range(game):
    game.extend_adapter("Arena.range_fields = lambda self: {'properties': {'others': {'type': 'string', 'enum': ['calm', 'wild']}}, 'required': ['others']}")
    assert problems_of(game, compare_task(ranges=[{**MAIN, "others": "wild"}])) == []
    assert problems_of(game, compare_task(ranges=[MAIN])) == ["ranges[0]: the key 'others' is missing"]
    found = problems_of(game, compare_task(ranges=[{**MAIN, "others": "slow"}]))
    assert len(found) == 1 and "ranges[0].others: must be one of" in found[0]


@pytest.mark.parametrize("code, reason", [
    ("Arena.range_fields = lambda self: {'properties': {'seeds': {'type': 'integer'}}}", r"range_fields\(\) redefines the common field 'seeds'"),
    ("Arena.task_fields = lambda self: {'properties': {'title': {'type': 'string'}}}", r"task_fields\(\) redefines the common field 'title'"),
    ("Arena.task_fields = lambda self: {'properties': {'players': {'type': 'array'}}}", "'players' is defined by"),
    ("Arena.task_fields = lambda self: {'properties': {'n': {'type': 'number', 'exclusiveMinimum': 0}}}", "the keyword 'exclusiveMinimum' is not supported"),
    ("Arena.task_fields = lambda self: {'properties': {'n': {'type': 'array', 'items': {'anyOf': []}}}}", r"properties.n.items: the keyword 'anyOf'"),
    ("Arena.range_fields = lambda self: {'properties': {'n': {'type': ['string', 'null']}}}", "the value of 'type' is not supported"),
    ("Arena.task_fields = lambda self: {'properties': {'n': {'type': 'object', 'additionalProperties': True}}}", "the value of 'additionalProperties'"),
    ("Arena.task_fields = lambda self: {'required': ['nothing']}", "requires 'nothing', which is no field"),
    ("Arena.task_fields = lambda self: {'n': {}}", r"task_fields\(\) must be"),
    ("Arena.task_fields = lambda self: 1 / 0", "ZeroDivisionError"),
])
def test_fields_the_runner_cannot_check_are_refused(game, code, reason):
    game.extend_adapter(code)
    with pytest.raises(ArenaError, match=reason) as error:
        game.catalog()
    assert "adapter.py" in str(error.value)


OWN_KIND = """
class Scout(arena_api.Kind):
    def fields(self):
        return {"properties": {"depth": {"type": "integer", "minimum": 1}}, "required": ["depth"]}

    def check(self, task):
        return ["depth: too deep"] if task["depth"] > 5 else []

    def ranges(self, task):
        return [arena_api.Range("scout", 100, task["depth"])]

    def work(self, task, ranges):
        return task["depth"]

    def run(self, context):
        pass


Arena.kinds = lambda self: {"scout": Scout()}
"""


def test_a_game_kind_has_its_own_fields_checks_and_ranges(game):
    game.extend_adapter(OWN_KIND)
    task = {"title": "t", "kind": "scout", "profile": "base", "depth": 3}
    assert problems_of(game, task) == []
    assert problems_of(game, {**task, "depth": 9}) == ["depth: too deep"]
    assert problems_of(game, {**task, "depth": 1}) == ["range 'scout': needs at least 2 seeds, one has no interval"]
    assert problems_of(game, {**task, "players": ["a", "b"]}) == ["unknown key 'players'"]


def test_a_kind_that_fails_on_a_task_is_a_problem_of_the_task(game):
    game.extend_adapter(OWN_KIND + "Scout.ranges = lambda self, task: task['nothing']")
    found = problems_of(game, {"title": "t", "kind": "scout", "profile": "base", "depth": 3})
    assert len(found) == 1 and "the kind 'scout' fails" in found[0] and "KeyError" in found[0]


def test_the_fingerprint_is_the_content_of_the_task(game):
    task = compare_task()
    same = arena_tasks.fingerprint(task)
    assert arena_tasks.fingerprint({**task, "$schema": "s", "title": "other", "description": "d", "portionCells": 3}) == same
    assert arena_tasks.fingerprint(dict(reversed(list(task.items())))) == same
    assert arena_tasks.fingerprint({**task, "players": ["b", "a"]}) != same
    assert arena_tasks.fingerprint({**task, "ranges": [MAIN]}) != same


def test_the_schema_file_holds_the_schema_of_every_kind(game):
    game.extend_adapter(OWN_KIND)
    catalog = game.catalog()
    text = arena_schema.schema_text(catalog.schemas)
    assert text == arena_schema.schema_text(game.catalog().schemas)
    document = json.loads(text)
    assert document["$schema"] == arena_schema.DRAFT
    compare, scout = document["anyOf"]
    assert (compare["properties"]["kind"], scout["properties"]["kind"]) == ({"const": "compare"}, {"const": "scout"})
    assert arena_schema.validate(compare_task(), compare) == []
    assert arena_schema.validate(compare_task(), scout) != []


@pytest.mark.parametrize("value, schema, valid", [
    (True, {"type": "integer"}, False),
    (True, {"type": "number"}, False),
    (1, {"const": True}, False),
    (True, {"enum": [1, 0]}, False),
    (1.0, {"enum": [1]}, True),
    ([1, True], {"uniqueItems": True}, True),
    ([[1], [1]], {"uniqueItems": True}, False),
    (11, {"maximum": 10}, False),
    ("abc", {"pattern": "b"}, True),
    ("abc", {"minimum": 1, "minItems": 1, "required": ["x"]}, True),
    (None, {"type": "null", "description": "an annotation is not a constraint"}, True),
])
def test_the_validator_reads_a_keyword_as_json_schema_does(value, schema, valid):
    arena_schema.check_schema(schema, "schema")
    assert (arena_schema.validate(value, schema) == []) == valid


def task_file(tmp_path, task, name: str = "from-entry") -> Path:
    """A task file in a folder that is no part of the game's checkout."""
    path = tmp_path / "elsewhere" / f"{name}.json"
    path.parent.mkdir(exist_ok=True)
    path.write_text(task if isinstance(task, str) else json.dumps(task), encoding="utf-8")
    return path


def test_a_task_file_outside_the_root_is_read_like_a_folder_task(game, tmp_path):
    path = task_file(tmp_path, compare_task())
    read = arena_tasks.read_task_file(game.catalog(), path)
    assert isinstance(read, arena_tasks.Task) and read.name == "from-entry"
    assert read.source == arena_tasks.Source("file", path.as_posix(), None)
    assert read.fingerprint == arena_tasks.fingerprint(compare_task())
    named = arena_tasks.read_task_file(game.catalog(), path, "the-entry-id")
    assert named.name == "the-entry-id" and named.source == arena_tasks.Source("entry", path.as_posix(), "the-entry-id")
    assert arena_tasks.problems(game.catalog(), read.name, read) == []
    game.write_task("task", compare_task())
    assert arena_tasks.load_task(game.catalog(), "task").source == arena_tasks.Source("folder", "lab/tasks/task.json")


def test_a_task_file_with_the_name_of_a_folder_task_is_refused_by_name(game, tmp_path):
    game.write_task("taken", compare_task(ranges=[{"name": "far", "first": 9000, "seeds": 10}], verdict=None))
    path = task_file(tmp_path, compare_task(), "taken")
    for read in (arena_tasks.read_task_file(game.catalog(), path), arena_tasks.read_task_file(game.catalog(), path, "taken")):
        assert isinstance(read, arena_tasks.InvalidTask) and "named 'taken'" in read.problems[0]
        assert arena_tasks.problems(game.catalog(), "taken", read) == read.problems
    assert isinstance(arena_tasks.read_task_file(game.catalog(), path, "free"), arena_tasks.Task)


def test_a_task_file_gives_every_problem_it_has(game, tmp_path):
    catalog = game.catalog()
    bad = compare_task(title=None, ranges=[MAIN, {**SIDE, "first": 1099}], verdict=verdict(player="a"))
    found = arena_tasks.problems(catalog, "from-entry", arena_tasks.read_task_file(catalog, task_file(tmp_path, bad)))
    assert len(found) >= 1 and any("title" in line for line in found), found
    ranges_only = compare_task(ranges=[MAIN, {**SIDE, "first": 1099}, {**SIDE, "name": "main", "first": 7000}], verdict=verdict(player="a"))
    found = arena_tasks.read_task_file(catalog, task_file(tmp_path, ranges_only)).problems
    assert len(found) == 3, found  # the overlap, the name and the verdict
    for task, reason in (({**compare_task(), "kind": "duel"}, "there is no kind"), ("{", "cannot be read")):
        found = arena_tasks.read_task_file(catalog, task_file(tmp_path, task)).problems
        assert len(found) == 1 and reason in found[0], found
    for name in ("a b", "../x"):
        found = arena_tasks.read_task_file(catalog, task_file(tmp_path, compare_task()), name).problems
        assert len(found) == 1 and "is not a task name" in found[0], found
    gone = arena_tasks.read_task_file(catalog, tmp_path / "nobody.json")
    assert isinstance(gone, arena_tasks.InvalidTask) and "cannot be read" in gone.problems[0]


def test_the_judged_seeds_of_a_task_file_are_held_by_fingerprint_and_by_the_folder(game, tmp_path):
    catalog = game.catalog()
    task = compare_task()
    read = arena_tasks.read_task_file(catalog, task_file(tmp_path, task))
    arena_tasks.register_of(catalog.project).claim(read.name, read.fingerprint, list(read.ranges), 1000, 100)
    again = arena_tasks.read_task_file(catalog, task_file(tmp_path, {**task, "title": "renamed"}))
    assert arena_tasks.problems(catalog, again.name, again) == []  # the same content starts again
    changed = arena_tasks.read_task_file(catalog, task_file(tmp_path, {**task, "players": ["a", "b", "c"]}))
    found = arena_tasks.problems(catalog, changed.name, changed)
    assert len(found) == 1 and "has played here as judged" in found[0], found
    game.write_task("neighbour", compare_task(ranges=[{"name": "theirs", "first": 40_000, "seeds": 50, "judged": True}], verdict=None))
    inside = arena_tasks.read_task_file(catalog, task_file(tmp_path, compare_task(ranges=[{"name": "mine", "first": 40_010, "seeds": 10}], verdict=None), "inside"))
    found = arena_tasks.problems(catalog, "inside", inside)
    assert len(found) == 1 and "'theirs'" in found[0] and "'neighbour'" in found[0], found


def test_a_task_file_is_seen_by_the_folder_only_while_it_is_passed_in(game, tmp_path):
    catalog = game.catalog()
    game.write_task("neighbour", compare_task(ranges=[{"name": "theirs", "first": 40_000, "seeds": 50, "judged": True}], verdict=None))
    outside = arena_tasks.read_task_file(catalog, task_file(tmp_path, compare_task(ranges=[{"name": "mine", "first": 40_010, "seeds": 10, "judged": True}], verdict=None)))
    assert arena_tasks.check_tasks(catalog, ["neighbour"])["neighbour"].problems == []  # a plain `list` never sees the file
    found = arena_tasks.check_tasks(catalog, ["neighbour"], outside)["neighbour"].problems
    assert len(found) == 1 and "'mine'" in found[0] and "'from-entry'" in found[0], found
