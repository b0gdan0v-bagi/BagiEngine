"""
Pictures of the `.glb` files of a file or a folder (tools/artgen/model3d/CLAUDE.md, "Pictures of a model"): one PNG of four views per
model and its `.artgen.json` beside it, rendered by blender_views.py in a headless Blender. Standard library only; the sources are
never written.

    python3 tools/artgen/model3d/model_views.py <file.glb|folder> --out <folder> [--blender P]

Exit 0: every model has its picture; 1: at least one failed, the others are made; 2: refused before Blender starts.
"""

import argparse
import hashlib
import json
import os
import queue
import subprocess
import sys
import tempfile
import threading
import time
from collections import deque
from dataclasses import dataclass
from pathlib import Path

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_blender  # noqa: E402
import artgen_model  # noqa: E402
import artgen_picks  # noqa: E402
import artgen_service  # noqa: E402

SCRIPT = Path(__file__).resolve().with_name("blender_views.py")
# The line blender_views.py reports on
EVENT_PREFIX = "ARTGEN_VIEW "
PICTURE_SUFFIX = ".png"
# What one model may take from one report of Blender to the next, its own start before the first model included
MODEL_TIMEOUT_S = 300.0
# How long a Blender that has said everything may take to end before it is killed
EXIT_TIMEOUT_S = 30.0
# What is kept of Blender's other output, for the sentence of a failure
NOISE_LINES = 8
HASH_BLOCK = 1 << 20


class Refused(Exception):
    """Why nothing is started, a sentence for the person."""


@dataclass(frozen=True)
class Model:
    source: Path
    name: str  # the path under the selection without the suffix, `/`-separated
    picture: Path
    sidecar: Path
    part: Path  # where Blender writes the picture before it counts


def select_models(source):
    """The models of a `.glb` or of a folder at any depth, as (file, path relative to the selection), ordered by that path."""
    source = Path(source)
    suffix = artgen_model.MODEL_SUFFIX
    if source.is_file():
        if source.suffix.lower() != suffix or artgen_picks.is_raw(source):
            raise Refused(f"{source} is not a model: a {suffix} is, the generator's {artgen_service.RAW_SUFFIX} is not")
        return [(source, Path(source.name))]
    if not source.is_dir():
        raise Refused(f"{source} is no file or folder")
    files = [path for path in source.rglob("*")
             if path.is_file() and path.suffix.lower() == suffix and not artgen_picks.is_raw(path)]
    if not files:
        raise Refused(f"{source} holds no {suffix}")
    return sorted(((path, path.relative_to(source)) for path in files), key=lambda pair: pair[1].as_posix())


def plan_models(selection, out):
    """Where each model's picture and sidecar go. Refuses a folder that holds the `.glb` of that name: the sidecar has the file name
    of a model's own provenance and would replace it."""
    models = []
    listings = {}
    for source, relative in selection:
        folder = out / relative.parent
        name = relative.stem
        if folder not in listings:
            listings[folder] = {entry.name.lower() for entry in folder.iterdir()} if folder.is_dir() else set()
        if (name + artgen_model.MODEL_SUFFIX).lower() in listings[folder]:
            raise Refused(f"{folder} holds {name}{artgen_model.MODEL_SUFFIX}: its {name}{artgen_service.PROVENANCE_SUFFIX} would be "
                          "overwritten, name another --out")
        models.append(Model(source, relative.with_suffix("").as_posix(), folder / (name + PICTURE_SUFFIX),
                            folder / (name + artgen_service.PROVENANCE_SUFFIX), folder / f".{name}.{os.getpid()}.part{PICTURE_SUFFIX}"))
    return models


def _discard(path):
    try:
        path.unlink(missing_ok=True)
    except OSError:
        pass


def _sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as file:
        while block := file.read(HASH_BLOCK):
            digest.update(block)
    return digest.hexdigest()


def _provenance(model, tell):
    """The object of the `.artgen.json` beside the model, empty when there is none to take."""
    path = model.source.with_name(model.source.stem + artgen_service.PROVENANCE_SUFFIX)
    if not path.is_file():
        return {}
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        tell(f"{model.name}: {path.name} cannot be read and is left out: {error}")
        return {}
    if not isinstance(data, dict):
        tell(f"{model.name}: {path.name} is not an object and is left out")
        return {}
    return data


def _event_of(line):
    """The report in a line of Blender's output, None for anything else. Blender's own output may stand before it on the line."""
    text = line.decode("utf-8", "replace")
    at = text.find(EVENT_PREFIX)
    if at < 0:
        return None
    try:
        event = json.loads(text[at + len(EVENT_PREFIX):])
    except ValueError:
        return None
    return event if isinstance(event, dict) else None


def _pump(stream, lines):
    try:
        for line in iter(stream.readline, b""):
            lines.put(line)
    except (OSError, ValueError):
        pass
    lines.put(None)


def _stop(process, grace):
    """Waits `grace` seconds for the process this run started, then kills it. Its output is not waited for: a child it left may hold
    the pipe open, so the reading thread is a daemon nobody joins."""
    try:
        process.wait(timeout=grace)
        return
    except subprocess.TimeoutExpired:
        process.kill()
    try:
        process.wait(timeout=EXIT_TIMEOUT_S)
    except subprocess.TimeoutExpired:
        pass


class _Run:
    """The models of one call that have no result yet, and the results."""

    def __init__(self, program, models, tell):
        self.program = program
        self.tell = tell
        self.total = len(models)
        self.ordinals = {model: number for number, model in enumerate(models, 1)}
        self.pending = list(models)
        self.made = []
        self.failed = []

    def _say(self, model, text):
        self.tell(f"[{self.ordinals[model]}/{self.total}] {model.name}: {text}")

    def fail(self, model, sentence):
        self.pending.remove(model)
        sentence = " ".join(str(sentence).split())
        self.failed.append({"model": model.name, "error": sentence})
        self._say(model, f"failed: {sentence}")

    def finish(self, model, event):
        """A model Blender is done with: its picture moved into place and its sidecar written, or its failure."""
        if event.get("ok") is not True:
            self.fail(model, event.get("error") or "Blender could not render it")
            return
        try:
            if not model.part.is_file():
                self.fail(model, "Blender reported it done but wrote no picture")
                return
            sidecar = _provenance(model, self.tell)
            sidecar["modelFile"] = {"file": model.source.name, "sha256": _sha256(model.source),
                                    "triangles": event.get("triangles"), "bounds": event.get("bounds")}
            os.replace(model.part, model.picture)
            model.sidecar.write_text(json.dumps(sidecar, indent=2) + "\n", encoding="utf-8")
        except OSError as error:
            _discard(model.picture)
            _discard(model.sidecar)
            self.fail(model, error)
            return
        self.pending.remove(model)
        self.made.append(str(model.picture))
        self._say(model, f"{event.get('triangles')} triangles")

    def render(self, job):
        """Starts Blenders until no model is left. One that dies or stalls fails the model it was on, and another takes the rest;
        one that never got to a model fails them all, since the next would end the same way."""
        while self.pending:
            started, current, reason = self._pass(job)
            if not self.pending:
                return
            if not started:
                for model in list(self.pending):
                    self.fail(model, reason)
            elif current in self.pending:
                self.fail(current, reason)

    def _pass(self, job):
        """One Blender over the models left: (whether it got to any, the one it was on when it ended, why it ended)."""
        models = list(self.pending)  # an index of the job is a place in this list
        entries = [{"source": str(model.source.resolve()), "picture": str(model.part.resolve())} for model in models]
        job.write_text(json.dumps({"models": entries}), encoding="utf-8")
        command = [self.program, "--background", "--factory-startup", "--python-exit-code", str(artgen_blender.EXIT_PYTHON_ERROR),
                   "--python", str(SCRIPT), "--", "--job", str(job)]
        try:
            process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        except OSError as error:
            return False, None, f"{self.program} cannot be run: {error}"
        lines = queue.Queue()
        threading.Thread(target=_pump, args=(process.stdout, lines), daemon=True).start()
        started, current, stalled = False, None, False
        noise = deque(maxlen=NOISE_LINES)
        grace = 0.0  # what an interrupted or stalled run gives it
        try:
            deadline = time.monotonic() + MODEL_TIMEOUT_S
            while self.pending:
                left = deadline - time.monotonic()
                try:
                    if left <= 0:
                        raise queue.Empty
                    line = lines.get(timeout=left)
                except queue.Empty:
                    stalled = True
                    break
                if line is None:
                    break
                event = _event_of(line)
                if event is None:
                    noise.append(line.decode("utf-8", "replace").strip())
                    continue
                index = event.get("index")
                if type(index) is not int or not 0 <= index < len(models) or models[index] not in self.pending:
                    continue
                if event.get("event") == "start":
                    current = models[index]
                elif event.get("event") == "done":
                    current = None
                    self.finish(models[index], event)
                else:
                    continue
                started = True
                deadline = time.monotonic() + MODEL_TIMEOUT_S
            grace = 0.0 if stalled else EXIT_TIMEOUT_S
        finally:
            _stop(process, grace)
        if stalled:
            reason = f"Blender did not answer in {MODEL_TIMEOUT_S:g} s"
        else:
            said = " ".join(line for line in noise if line)[-artgen_blender.ERROR_TAIL:]
            reason = f"Blender exited with {process.returncode}" + (f": {said}" if said else "")
        return started, current, reason


def _refusal(sentence):
    return {"ok": False, "made": [], "failed": [], "error": sentence}


def make_views(source, out, blender=None, tell=print):
    """A picture and a sidecar in `out` for every model of `source`, the folders under it mirrored. Answers
    {"ok", "made": [picture paths], "failed": [{"model", "error"}], "error": why nothing was started, else None} and raises nothing;
    `tell` gets a line per model and a last one with the counts."""
    out = Path(out)
    try:
        selection = select_models(source)
        program = artgen_blender.find_blender(blender)
        if program is None:
            raise Refused(f"no Blender found: name it with --blender or {artgen_blender.BLENDER_SETTING} of local.json")
        models = plan_models(selection, out)
        # A model that fails must not be left with the picture of an earlier run
        for model in models:
            model.picture.parent.mkdir(parents=True, exist_ok=True)
            model.picture.unlink(missing_ok=True)
            model.sidecar.unlink(missing_ok=True)
    except Refused as error:
        return _refusal(str(error))
    except OSError as error:
        return _refusal(f"the pictures cannot be made: {error}")
    run = _Run(program, models, tell)
    try:
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
            try:
                run.render(Path(folder) / "job.json")
            finally:
                for model in models:
                    _discard(model.part)
    except OSError as error:  # pictures may be written by now, so this is no refusal: the models left have failed
        for model in list(run.pending):
            run.fail(model, f"the pictures cannot be made: {error}")
    failed = f"; {len(run.failed)} failed" if run.failed else ""
    tell(f"{len(run.made)} of {run.total} models have a picture in {out}{failed}")
    return {"ok": not run.failed, "made": run.made, "failed": run.failed, "error": None}


def add_arguments(parser):
    """The command line of this module, also `artgen.py views`."""
    parser.add_argument("source", type=Path, help="a .glb, or a folder searched at any depth")
    parser.add_argument("--out", type=Path, required=True, help="the folder of the pictures and their .artgen.json")
    parser.add_argument("--blender", help="the Blender program")


def run_command(arguments):
    """The exit code of parsed arguments."""
    # A name the console cannot show must not end the run
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="replace")
    answer = make_views(arguments.source, arguments.out, arguments.blender, tell=lambda line: print(line, flush=True))
    if answer["error"]:
        print(answer["error"], file=sys.stderr)
        return 2
    return 0 if answer["ok"] else 1


def main(argv=None):
    parser = argparse.ArgumentParser(prog="model_views.py", description="Pictures of .glb models, made in a headless Blender.")
    add_arguments(parser)
    return run_command(parser.parse_args(argv))


if __name__ == "__main__":
    sys.exit(main())
