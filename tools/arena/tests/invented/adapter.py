"""The adapter of the invented game of these tests: `program.py` rates participants on seeds; no real game is behind it."""

import json
from pathlib import Path

import arena_api

# A game field of a task or of a range, and the flag of the program it becomes.
SWITCHES = (("sleepSeconds", "--sleep"), ("failFrom", "--fail-from"), ("gate", "--gate"), ("boost", "--boost"))


class Finals(arena_api.Kind):
    """A kind of the game's own: the whole crew plays the first range, then the one of the others with the best tally plays the
    second against the first of the crew, so what it asks for depends on the answers."""

    def fields(self):
        name = {"type": "string", "minLength": 1}
        number = {"type": "integer", "minimum": 0}
        seeds = {"type": "object", "properties": {"name": name, "first": number, "seeds": number, "judged": {"type": "boolean"}},
                 "required": ["name", "first", "seeds"], "additionalProperties": False}
        return {"properties": {"crew": {"type": "array", "items": name, "minItems": 2, "uniqueItems": True},
                               "ranges": {"type": "array", "items": seeds, "minItems": 2}},
                "required": ["crew", "ranges"]}

    def ranges(self, task):
        return [arena_api.Range.of(declared) for declared in task["ranges"]]

    def work(self, task, ranges):
        return len(task["crew"]) * ranges[0].seeds + 2 * ranges[1].seeds

    def run(self, context):
        crew = tuple(context.task["crew"])
        heats, final = (context.range(declared["name"]) for declared in context.task["ranges"][:2])
        lines = [context.task["title"]]
        first = self.play(context, crew, heats, 1, lines)
        best = max(range(1, len(crew)), key=lambda index: first[index].paired["tally"].mean)
        self.play(context, (crew[0], crew[best]), final, 2, lines)

    def play(self, context, crew, held, number, lines):
        context.stage(held.name, number, 2)
        step = max(2, context.portion_cells // len(crew))
        portions = []
        for done in range(0, held.seeds, step):
            portions.append(context.play(crew, held.first + done, min(step, held.seeds - done), held.others, held.fields))
            pooled = arena_api.pool(portions)
            rows = [[name, entry.own["tally"].mean, ",".join(entry.own)] for name, entry in zip(crew, pooled)]
            context.tables([arena_api.Table(held.name, ["participant", "tally", "metrics"], rows)])
            context.report("\n".join(lines + [f"{held.name} {row}" for row in rows]) + "\n")
        lines += [f"{held.name} {name} {entry}" for name, entry in zip(crew, pooled)]
        context.report("\n".join(lines) + "\n")
        return pooled


class Arena(arena_api.Arena):
    portion_cells = 40

    def program(self):
        return Path("build/program.py")

    def files(self, task):
        return [Path("data") / f"{task['profile']}.json"]

    def command(self, call):
        played = ["--first", str(call.first), "--seeds", str(call.seeds)] if call.case is None else ["--case", json.dumps(call.case.params)]
        arguments = ["--participants", ",".join(call.participants), *played,
                     "--profile", f"data/{call.fields['profile']}.json", "--threads", str(call.threads)]
        if call.others is not None:
            arguments += ["--others", call.others]
        for key, flag in SWITCHES:
            if key in call.fields:
                arguments += [flag, str(call.fields[key])]
        return arguments

    def read(self, call, output):
        answer = json.loads(output)
        if call.case is not None:
            return arena_api.case_cells([one["own"] for one in answer["participants"]])

        def metrics(values):
            return {name: arena_api.Cell(value["mean"], value["half"], answer["seeds"]) for name, value in values.items()}

        return arena_api.Cells(arena_api.Entry(metrics(one["own"]), None if one["paired"] is None else metrics(one["paired"]))
                               for one in answer["participants"])

    def kinds(self):
        return {"finals": Finals()}

    def task_fields(self):
        return {"properties": {"profile": {"type": "string", "pattern": "^[a-z]+$"},
                               "sleepSeconds": {"type": "number", "minimum": 0},
                               "failFrom": {"type": "integer", "minimum": 0},
                               "gate": {"type": "string", "minLength": 1}},
                "required": ["profile"]}

    def range_fields(self):
        return {"properties": {"boost": {"type": "number"}}, "required": []}
