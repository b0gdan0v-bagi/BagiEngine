"""The register of seeds: its three sources, who may share a range, the claim of a portion and how the list is written."""

import json
import os
import threading
import time

import pytest

import arena_host
import arena_tasks
from arena_api import ArenaError, Range
from conftest import compare_task, one_range

JUDGED = Range("verdict", 1000, 100, judged=True)
FREE = Range("look", 5000, 100)


def game_list(game, *ranges) -> None:
    """The game's file of played ranges, named in the rules block."""
    (game.root / "lab" / "played.json").write_text(json.dumps({"ranges": list(ranges)}), encoding="utf-8")
    game.block["seedRanges"] = "lab/played.json"
    game.write_rules()


def problems_of(game, task) -> list:
    game.write_task("task", task)
    return arena_tasks.problems(game.catalog(), "task")


def register(game):
    return arena_tasks.register_of(game.catalog().project)


@pytest.mark.parametrize("played_judged, wanted_judged, free", [
    (None, False, False), (True, False, False), (False, True, False), (False, False, True)])
def test_the_game_list_holds_seeds_when_either_side_is_judged(game, played_judged, wanted_judged, free):
    played = {"first": 90, "seeds": 20, "what": "an old run"}
    if played_judged is not None:  # left out, an entry is judged
        played["judged"] = played_judged
    game_list(game, played)
    found = problems_of(game, one_range(100, 50, judged=wanted_judged))
    assert (found == []) == free, found
    assert free or ("played.json" in found[0] and "an old run" in found[0] and "90 .. 109" in found[0])


def test_ranges_that_only_touch_do_not_meet(game):
    game_list(game, {"first": 90, "seeds": 10, "what": "before"}, {"first": 150, "seeds": 10, "what": "after"})
    assert problems_of(game, one_range(100, 50, judged=True)) == []


@pytest.mark.parametrize("mine, theirs, free", [(True, False, False), (False, True, False), (False, False, True)])
def test_the_other_tasks_hold_their_declared_ranges(game, mine, theirs, free):
    game.write_task("neighbour", one_range(149, 20, judged=theirs, name="theirs"))
    found = problems_of(game, one_range(100, 50, judged=mine))
    assert (found == []) == free, found
    assert free or "the range 'theirs' (149 .. 168" in found[0] and "'neighbour'" in found[0]


def test_a_copy_of_a_task_is_another_owner_of_its_ranges(game):
    game.write_task("copy", compare_task())
    found = problems_of(game, compare_task())
    assert len(found) == 1 and "'copy'" in found[0]


def test_a_task_that_cannot_be_played_holds_nothing(game):
    game.write_task("broken", {**one_range(100, 50, judged=True), "title": ""})
    game.write_task("not-json", "{")
    assert problems_of(game, one_range(100, 50, judged=True)) == []


@pytest.mark.parametrize("played_judged, wanted_judged, free", [(True, False, False), (False, True, False), (False, False, True)])
def test_the_seeds_played_here_are_held_against_other_tasks(game, played_judged, wanted_judged, free):
    register(game).claim("earlier", "somebody-else", [Range("r", 100, 50, judged=played_judged)], 100, 50)
    found = problems_of(game, one_range(120, 50, judged=wanted_judged))
    assert (found == []) == free, found
    assert free or "'earlier' has played here" in found[0]


def test_a_task_may_play_its_own_seeds_again(game):
    task = compare_task()
    game.write_task("task", task)
    loaded = arena_tasks.load_task(game.catalog(), "task")
    register(game).claim("task", loaded.fingerprint, list(loaded.ranges), 1000, 100)
    assert problems_of(game, {**task, "title": "renamed"}) == []
    changed = {key: value for key, value in task.items() if key != "verdict"}  # another content, so another owner
    found = problems_of(game, changed)
    assert len(found) == 1 and "has played here as judged" in found[0], found


def claimed(game) -> list:
    return [(played.first, played.seeds, played.judged, played.fingerprint) for played in register(game).played_here()]


def test_a_claim_records_its_portion_and_joins_what_touches_it(game):
    wide = [Range("verdict", 1000, 100, judged=True), FREE]
    held = register(game)
    held.claim("t", "f", wide, 1000, 10)
    held.claim("t", "f", wide, 1030, 10)
    assert claimed(game) == [(1000, 10, True, "f"), (1030, 10, True, "f")]
    held.claim("t", "f", wide, 1010, 20)
    held.claim("t", "f", wide, 1005, 10)  # again, as a run of the same task would
    held.claim("t", "f", wide, 5000, 10)
    held.claim("u", "g", [Range("look", 5010, 10)], 5010, 10)
    assert claimed(game) == [(1000, 40, True, "f"), (5000, 10, False, "f"), (5010, 10, False, "g")]


@pytest.mark.parametrize("first, seeds", [(999, 10), (1095, 10), (3000, 10), (1000, 101)])
def test_a_claim_outside_every_range_of_the_task_is_a_bug_of_its_kind(game, first, seeds):
    with pytest.raises(ArenaError, match="lies in none of its ranges"):
        register(game).claim("t", "f", [JUDGED, FREE], first, seeds)
    assert claimed(game) == []


def test_a_claim_the_lists_hold_against_it_writes_nothing(game):
    game_list(game, {"first": 1090, "seeds": 5, "what": "published", "judged": False})
    register(game).claim("t", "f", [JUDGED], 1000, 10)
    with pytest.raises(ArenaError, match="'t' has played here as judged"):
        register(game).claim("u", "g", [Range("r", 1005, 10)], 1005, 10)
    with pytest.raises(ArenaError, match="published"):
        register(game).claim("t", "f", [JUDGED], 1080, 20)
    assert claimed(game) == [(1000, 10, True, "f")]


@pytest.mark.parametrize("text", [None, "{", '{"ranges": [{"first": 1, "seeds": 2}]}', '{"ranges": [{"first": 1, "seeds": 2, "what": "w", "judge": false}]}'])
def test_a_game_list_that_cannot_be_trusted_stops_the_task(game, text):
    game_list(game)
    path = game.root / "lab" / "played.json"
    if text is None:
        path.unlink()
    else:
        path.write_text(text, encoding="utf-8")
    found = problems_of(game, one_range(100, 50))
    assert len(found) == 1 and "played.json" in found[0], found


def test_a_broken_local_list_is_never_taken_for_an_empty_one(game):
    held = register(game)
    held.local.parent.mkdir(parents=True)
    held.local.write_text('{"ranges": [', encoding="utf-8")
    assert "seeds.json" in problems_of(game, one_range(100, 50))[0]
    with pytest.raises(ArenaError, match="seeds.json"):
        held.claim("t", "f", [JUDGED], 1000, 10)
    assert held.local.read_text(encoding="utf-8") == '{"ranges": ['


def test_a_file_is_replaced_while_a_reader_has_it_open(tmp_path, monkeypatch):
    path = tmp_path / "list.json"
    arena_host.write_atomic(path, "old\n")
    opened, close, refused = threading.Event(), threading.Event(), threading.Event()
    pause = time.sleep

    def hold():
        with path.open("rb"):
            opened.set()
            close.wait(60)

    def paused_between_tries(seconds):
        refused.set()
        close.set()
        reader.join(60)
        pause(seconds)

    reader = threading.Thread(target=hold)
    reader.start()
    assert opened.wait(60)
    monkeypatch.setattr(arena_host.time, "sleep", paused_between_tries)
    arena_host.write_atomic(path, "new ü\n")
    close.set()  # where an open file can be replaced the writer never paused
    reader.join(60)
    assert refused.is_set() == (os.name == "nt")
    assert path.read_bytes() == "new ü\n".encode("utf-8")
    assert [child.name for child in tmp_path.iterdir() if child.name.startswith("list")] == ["list.json"]
