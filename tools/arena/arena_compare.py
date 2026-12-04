"""The engine's kind `compare`: participants on the same seeds, their differences to the first and a verdict by the task's rule."""

from __future__ import annotations

from arena_api import ArenaError, Kind, Range

CONDITIONS = ("above", "notBelow")
_NAME = {"type": "string", "minLength": 1}
_NAMES = {"type": "array", "items": _NAME, "uniqueItems": True}


class Compare(Kind):
    def __init__(self, range_object: dict):
        self._range_object = range_object  # the schema of a range, with the game's range fields

    def fields(self) -> dict:
        verdict = {"type": "object", "additionalProperties": False, "required": ["player", "metric"],
                   "properties": {"player": _NAME, "metric": _NAME,
                                  "above": {**_NAMES, "description": "ranges where the player's difference to the first must be above 0"},
                                  "notBelow": {**_NAMES, "description": "ranges where that difference must not be below 0"}}}
        return {"properties": {"players": {"type": "array", "items": _NAME, "minItems": 2, "uniqueItems": True,
                                           "description": "the first is what the others are compared with"},
                               "ranges": {"type": "array", "items": self._range_object, "minItems": 1},
                               "verdict": verdict},
                "required": ["players", "ranges"]}

    def check(self, task: dict) -> list[str]:
        if "verdict" not in task:
            return []
        verdict, players = task["verdict"], task["players"]
        problems = []
        if verdict["player"] not in players:
            problems.append(f"verdict.player: '{verdict['player']}' is not one of the players")
        elif verdict["player"] == players[0]:
            problems.append(f"verdict.player: '{verdict['player']}' is the first player, which the others are compared with")
        if not any(verdict.get(condition) for condition in CONDITIONS):
            problems.append("verdict: names no range in 'above' or 'notBelow', so it would always pass")
        judged = {}
        for declared in task["ranges"]:
            judged.setdefault(declared["name"], declared.get("judged", False))
        for condition in CONDITIONS:
            for name in verdict.get(condition, []):
                if name not in judged:
                    problems.append(f"verdict.{condition}: there is no range '{name}'")
                elif not judged[name]:
                    problems.append(f"verdict.{condition}: the range '{name}' is not judged")
        return problems

    def ranges(self, task: dict) -> list[Range]:
        return [Range.of(declared) for declared in task["ranges"]]

    def work(self, task: dict, ranges: list[Range]) -> int:
        return len(task["players"]) * sum(held.seeds for held in ranges)

    def run(self, context) -> None:
        raise ArenaError("the kind 'compare' cannot be played yet")
