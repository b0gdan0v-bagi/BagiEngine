"""The adapter of the invented game of these tests: `program.py` rates participants on seeds; no real game is behind it."""

import json
from pathlib import Path

import arena_api

# A game field of a task or of a range, and the flag of the program it becomes.
SWITCHES = (("sleepSeconds", "--sleep"), ("failFrom", "--fail-from"), ("boost", "--boost"))


class Arena(arena_api.Arena):
    portion_cells = 40

    def program(self):
        return Path("build/program.py")

    def files(self, task):
        return [Path("data") / f"{task['profile']}.json"]

    def command(self, call):
        arguments = ["--participants", ",".join(call.participants), "--first", str(call.first), "--seeds", str(call.seeds),
                     "--profile", f"data/{call.fields['profile']}.json", "--threads", str(call.threads)]
        if call.others is not None:
            arguments += ["--others", call.others]
        for key, flag in SWITCHES:
            if key in call.fields:
                arguments += [flag, str(call.fields[key])]
        return arguments

    def read(self, call, output):
        answer = json.loads(output)

        def metrics(values):
            return {name: arena_api.Cell(value["mean"], value["half"], answer["seeds"]) for name, value in values.items()}

        return arena_api.Cells(arena_api.Entry(metrics(one["own"]), None if one["paired"] is None else metrics(one["paired"]))
                               for one in answer["participants"])

    def task_fields(self):
        return {"properties": {"profile": {"type": "string", "pattern": "^[a-z]+$"},
                               "sleepSeconds": {"type": "number", "minimum": 0},
                               "failFrom": {"type": "integer", "minimum": 0}},
                "required": ["profile"]}

    def range_fields(self):
        return {"properties": {"boost": {"type": "number"}}, "required": []}
