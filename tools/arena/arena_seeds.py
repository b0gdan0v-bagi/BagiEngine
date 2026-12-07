"""The register of seed ranges: no verdict is made on seeds somebody has looked at (`tools/arena/CLAUDE.md`, "Seeds")."""

from __future__ import annotations

import json
from dataclasses import dataclass
from pathlib import Path

import arena_host
import arena_schema
from arena_api import ArenaError, Range

LOCAL_NAME = "seeds.json"


def _list_schema(properties: dict, required: tuple) -> dict:
    entry = {"type": "object", "properties": {"first": {"type": "integer", "minimum": 0}, "seeds": {"type": "integer", "minimum": 1}, **properties},
             "required": ["first", "seeds", *required], "additionalProperties": False}
    return {"type": "object", "properties": {"ranges": {"type": "array", "items": entry}}, "required": ["ranges"], "additionalProperties": False}


GAME_LIST = _list_schema({"judged": {"type": "boolean"}, "what": {"type": "string"}}, ("what",))
LOCAL_LIST = _list_schema({"judged": {"type": "boolean"}, "task": {"type": "string"}, "fingerprint": {"type": "string"}}, ("judged", "task", "fingerprint"))


@dataclass(frozen=True)
class Played:
    """Seeds of one of the lists. `fingerprint` is the owner of an entry of the local list; the game's entries have none."""

    first: int
    seeds: int
    judged: bool
    what: str  # the game's note, or the name of the task that played
    fingerprint: str | None = None


def span(held) -> str:
    return f"{held.first} .. {held.first + held.seeds - 1}"


def overlap(one, other) -> bool:
    return one.first < other.first + other.seeds and other.first < one.first + one.seeds


def conflict(one, other) -> bool:
    """Whether two ranges of different owners must not both exist."""
    return (one.judged or other.judged) and overlap(one, other)


def judged_portion(ranges: list[Range], first: int, seeds: int) -> bool | None:
    """Whether the seeds `first .. first + seeds - 1` of a task are judged: they are when any of the `ranges` that holds them
    all is. None when none of them does."""
    holders = [held.judged for held in ranges if held.first <= first and first + seeds <= held.first + held.seeds]
    return any(holders) if holders else None


def _read_list(path: Path, schema: dict) -> list[dict]:
    try:
        document = arena_schema.parse(arena_host.read_text(path))
    except (OSError, ValueError) as error:
        raise ArenaError(f"{path}: the list of seed ranges cannot be read: {error}") from error
    problems = arena_schema.validate(document, schema)
    if problems:
        raise ArenaError(f"{path}: {'; '.join(problems)}")
    return document["ranges"]


class Register:
    """The played ranges: the game's file `game_file` (or None) and the list `local` of this PC. The runner writes only the
    local one, and only for the run that plays, so no two processes write it at once."""

    def __init__(self, local: Path, game_file: Path | None):
        self.local = local
        self.game_file = game_file

    def played_by_game(self) -> list[Played]:
        if self.game_file is None:
            return []
        return [Played(entry["first"], entry["seeds"], entry.get("judged", True), entry["what"]) for entry in _read_list(self.game_file, GAME_LIST)]

    def played_here(self) -> list[Played]:
        if not self.local.exists():
            return []
        return [Played(entry["first"], entry["seeds"], entry["judged"], entry["task"], entry["fingerprint"])
                for entry in _read_list(self.local, LOCAL_LIST)]

    def _played_conflicts(self, wanted, label: str, fingerprint: str, game: list[Played], here: list[Played]) -> list[str]:
        found = [f"{label} overlaps the seeds {span(played)} of {self.game_file.name}{' (judged)' if played.judged else ''}: {played.what}"
                 for played in game if conflict(wanted, played)]
        found += [f"{label} overlaps the seeds {span(played)} the task '{played.what}' has played here{' as judged' if played.judged else ''}"
                  for played in here if played.fingerprint != fingerprint and conflict(wanted, played)]
        return found

    def conflicts(self, ranges: list[Range], fingerprint: str, declared: dict[str, list[Range]]) -> list[str]:
        """What stands against a task's `ranges`: the two lists and the ranges the other tasks declare, by task name."""
        game, here = self.played_by_game(), self.played_here()
        found = []
        for wanted in ranges:
            label = f"range '{wanted.name}' ({span(wanted)}{', judged' if wanted.judged else ''})"
            found += self._played_conflicts(wanted, label, fingerprint, game, here)
            found += [f"{label} overlaps the range '{other.name}' ({span(other)}{', judged' if other.judged else ''}) of the task '{task}'"
                      for task, others in declared.items() for other in others if conflict(wanted, other)]
        return found

    def claim(self, task: str, fingerprint: str, ranges: list[Range], first: int, seeds: int) -> None:
        """Records that the task is about to play the seeds `first .. first + seeds - 1`, which must lie in one of its
        `ranges`; refused with nothing written when the lists hold them against it."""
        judged = judged_portion(ranges, first, seeds)
        wanted = Played(first, seeds, bool(judged), task, fingerprint)
        label = f"the portion {span(wanted)} of the task '{task}'"
        if judged is None:
            raise ArenaError(f"{label} lies in none of its ranges: a bug of its kind")
        here = self.played_here()
        found = self._played_conflicts(wanted, label, fingerprint, self.played_by_game(), here)
        if found:
            raise ArenaError("; ".join(found))
        start, end, kept = first, first + seeds, []
        for played in here:  # intervals of one owner that touch become one
            if played.fingerprint == fingerprint and played.judged == wanted.judged and played.first <= end and start <= played.first + played.seeds:
                start, end = min(start, played.first), max(end, played.first + played.seeds)
            else:
                kept.append(played)
        kept.append(Played(start, end - start, wanted.judged, task, fingerprint))
        entries = [{"first": played.first, "seeds": played.seeds, "judged": played.judged, "task": played.what, "fingerprint": played.fingerprint}
                   for played in sorted(kept, key=lambda played: (played.first, played.fingerprint))]
        arena_host.write_atomic(self.local, json.dumps({"ranges": entries}, indent=1, ensure_ascii=False) + "\n")
