"""The program of the invented game: what a participant gets on a seed is a function of (participant, seed, others) and of its
strength in the profile, so equal arguments give equal output. `--case` plays one case of parameters instead of seeds.
`--sleep` and `--fail-from` make a slow or a failing portion, `--gate` one that lasts until a test lets it end."""

import argparse
import hashlib
import json
import math
import os
import sys
import time
from pathlib import Path

REACH_ABOVE = 0.6
OWN_NOISE = 0.2
TALLY_SCALE = 10.0
# A portion nobody lets through ends by itself, whatever became of the test.
GATE_SECONDS = 300.0


def draw(*parts) -> float:
    """A number of [0, 1) fixed by `parts`."""
    digest = hashlib.sha256("|".join(str(part) for part in parts).encode("utf-8")).digest()
    return int.from_bytes(digest[:8], "big") / 2**64


def interval(values: list) -> dict:
    count = len(values)
    mean = sum(values) / count
    if count < 2:
        return {"mean": mean, "half": 0.0}
    variance = sum((value - mean) ** 2 for value in values) / (count - 1)
    return {"mean": mean, "half": 1.96 * math.sqrt(variance / count)}


def wait_at(gate: Path, mark: str, threads: int) -> bool:
    """Says in `<mark>.started` which process plays the portion on how many threads, and waits for the file `open` or
    `<mark>.open`; false when none came. The mark is the portion's first seed, or a case's parameters."""
    note = gate / f"{mark}.tmp"
    note.write_text(json.dumps({"pid": os.getpid(), "threads": threads}), encoding="utf-8")
    os.replace(note, gate / f"{mark}.started")
    deadline = time.monotonic() + GATE_SECONDS
    while not (gate / "open").exists() and not (gate / f"{mark}.open").exists():
        if time.monotonic() > deadline:
            return False
        time.sleep(0.02)
    return True


def solve(name: str, case: dict, strength: dict) -> dict:
    """What a participant gets on a case: an `error` that shrinks with `step` and grows with `stiffness`, smaller for a
    stronger participant, and the `work` the step costs. The participant a case names in `diverges` has no error."""
    step = case.get("step", 1.0)
    own = {"work": 1.0 / step}
    if case.get("diverges") != name:
        own["error"] = step * step * (1.0 - strength.get(name, 0.0)) * case.get("stiffness", 1.0)
    return own


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--participants", required=True)
    parser.add_argument("--first", type=int)
    parser.add_argument("--seeds", type=int)
    parser.add_argument("--case", type=json.loads)
    parser.add_argument("--profile", required=True)
    parser.add_argument("--others", default="calm")
    parser.add_argument("--threads", type=int, default=1)
    parser.add_argument("--boost", type=float, default=0.0)
    parser.add_argument("--sleep", type=float, default=0.0)
    parser.add_argument("--fail-from", type=int)
    parser.add_argument("--gate", type=Path)
    options = parser.parse_args()
    if options.case is None and (options.first is None or options.seeds is None):
        parser.error("give --first and --seeds, or --case")
    mark = options.first if options.case is None else "_".join(f"{key}={value}" for key, value in options.case.items())
    time.sleep(options.sleep)
    if options.gate and not wait_at(options.gate, mark, options.threads):
        print("invented: nobody opened the gate", file=sys.stderr)
        return 4
    if options.case is None and options.fail_from is not None and options.first + options.seeds > options.fail_from:
        print(f"invented: the seeds from {options.fail_from} on cannot be played", file=sys.stderr)
        return 3
    with open(options.profile, encoding="utf-8") as file:
        strength = json.load(file)
    names = options.participants.split(",")
    if options.case is not None:
        print(json.dumps({"participants": [{"name": name, "own": solve(name, options.case, strength)} for name in names]}))
        return 0
    seeds = range(options.first, options.first + options.seeds)
    results = []
    for name in names:
        # The seed's own luck is shared by the participants, so a paired difference is narrower than the values are.
        values = [draw("seed", seed, options.others) + OWN_NOISE * draw(name, seed, options.others) + strength.get(name, 0.0) for seed in seeds]
        results.append({"reach": [float(value > REACH_ABOVE) for value in values], "tally": [TALLY_SCALE * value + options.boost for value in values]})
    answer = []
    for index, (name, mine) in enumerate(zip(names, results)):
        own = {metric: interval(values) for metric, values in mine.items()}
        paired = None
        if index > 0:
            paired = {metric: interval([value - base for value, base in zip(values, results[0][metric])]) for metric, values in mine.items()}
        answer.append({"name": name, "own": own, "paired": paired})
    print(json.dumps({"seeds": options.seeds, "participants": answer}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
