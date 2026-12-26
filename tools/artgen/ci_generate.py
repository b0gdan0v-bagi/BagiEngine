#!/usr/bin/env python3
"""
The generation step of the `artgen` CI pipeline of an app or of the engine (tools/artgen/ci/CLAUDE.md). Standard library only.

    ARTGEN_SUBJECT="a white knight" python3 tools/artgen/ci_generate.py --app-root . --preset <name> --count 4
                                          [--subject-file <file>] [--any-app] [--seed N] [--out <folder>]
                                          [--generator comfyui|fake] [--url URL] [--blender PATH] [--cancel-file PATH]
                                          [--max-order-bytes N]

The subject comes from the environment, or from a file. In the env form a person's free text goes through
`env = { ARTGEN_SUBJECT = ... }` and no command line: a step runs without a shell, so the text would become arguments split at spaces;
it is a single line of at most MAX_SUBJECT characters. A pipeline param with `todo` comes as the file the CI writes
(`--subject-file ${params.subject.file}`), of the typed text or a todo entry's: UTF-8 of at most MAX_FILE_BYTES (of an entry the
title, a blank line and the body), joined into one line (every run of whitespace is one space) and, past
MAX_FILE_SUBJECT characters, cut at the last space within the limit (a hard cut without one); the run says so on stdout (`subject
cut: ...`, a line that does not start with `[`). The file wins when `ARTGEN_SUBJECT` is set too. `--count` is read here (1 to
MAX_CI_COUNT, of each object), as the CI hands it over as plain text, and the preset is a name the app (or the engine's starters) has.

`--any-app` is the engine's own pipeline: `--app-root` is the engine's checkout, which only takes the outputs. The project the run is
for is named by `ARTGEN_APP` (the environment only; artgen_store.is_app_name) and goes into the provenance, the model store's folder
and a `for the app <name>` line; the presets are the engine's starters, no sketch or reference is read from the checkout, and a run
of no 3D model still leaves the scene's and the models' folders, which that pipeline declares for every run.

With `--any-app` a subject file with the marker line of an order (ci/order/CLAUDE.md) is no subject. The order is written into a
temporary folder that goes with the run, and that folder is where presets, workflows, sketches and references are read from (the
engine's starters come after them); the order's preset replaces `--preset`, its objects are the subject, and its `app`, when it has
one, must be ARTGEN_APP. Without `--any-app` such a file is refused. `--max-order-bytes` lets a caller that did not get the order
from the CI give a larger one; a plain subject stays at MAX_FILE_BYTES.

A subject file whose text has a line `subjects:` orders many objects in one run: every line after it (blank and `#` lines aside)
is `- name: text` or `- name [preset]: text` (the dash is optional; without a preset the run's). `--count` pictures are made of each,
as `<name>_<seed>.png`, with seeds unique in the run, and a picture `artgen/sketches/<name>.png` of the app root is the shape of
that object (a `structure` reference). One object, or a count above the service's most, is made in several service runs; extra
images of a preset's `regenerate` are made only for a plain run that fits one.

A run of model presets (tools/artgen/ci/CLAUDE.md, "Model runs") generates into a new folder of the machine's model store
(artgen_store.py) and then, with ComfyUI taken down, hands on the pictures, the scene and the models (artgen_ci_models.py): the
images' folder and the two named after it, all three empty or new. It needs a Blender and no object of another kind. Their progress
lines start `pictures:` or `scene:`.

One art job of a machine uses the GPU at a time (artgen_gpu_lock.py): a run that passed every refusal waits for the others, says
so once, and holds the lock until ComfyUI is down and the Blender work of a model run is done. `--cancel-file` ends a run, also a
waiting one, once that file exists: the generator is told at once, a phase that cannot be told (the start of ComfyUI, one model in
Blender) ends first.

A picture that fails is made again (ATTEMPTS in all) and then left out with a `warning:` line; MAX_LOST_IN_A_ROW left out in a row,
or an error of a later service run, ends the run early. A run that made any picture exits 0, so the CI hands them on.

Exit codes: 0 done (a failed check or a lost picture is data, not an error), 1 the run could not be made (ComfyUI not installed, not
reachable or not started, the GPU lock cannot be opened, an error before the first picture, no image, no model with a picture), 2 a
refusal before anything ran (bad subject, a subject file that is missing, too big, no UTF-8, with a control character or empty, bad
count, preset or folder, a paid preset, a missing or bad ARTGEN_APP with --any-app, a refused order or one for another app, models
mixed with another kind, models without a Blender; nothing is written), 130 cancelled (Ctrl+C or `--cancel-file`).

ComfyUI is brought up here and taken down after (`bring_up`): a local one that is installed but not running is started and stopped when
the run ends (a `finally`: success, failure, Ctrl+C; a CI cancel or timeout kills the step, so none runs, and the next run stops
what survived); one an earlier job left (its pid file is ours) is used and stopped too; one started by hand is used and
left. `--keep-comfyui` leaves what this run started and ends a lease on it (`artgen_setup.keep`); a job itself never arms one.
Nothing is ever installed from here.

A paid provider (one with no `local_setup`: Gemini) is refused whatever the generator: a page must not spend money, and the CI
machine holds no key. The images go to `CI_OUT` (default `<app root>/artgen/out/ci`), an empty or new folder: a run's folder is its
own, and it is what the pipeline's `artifacts` hands on. The progress is ninja-like lines `[k/n] <file name>`, one per finished image
(`n` grows by the extra images of a preset's `regenerate`), which the CI reads for its percent; no other line starts that way.
"""

import argparse
import contextlib
import json
import os
import random
import re
import sys
import tempfile
import unicodedata
import urllib.parse
from collections import namedtuple
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import artgen  # noqa: E402
import artgen_blender  # noqa: E402
import artgen_ci  # noqa: E402
import artgen_ci_models  # noqa: E402
import artgen_gpu_lock  # noqa: E402
import artgen_order  # noqa: E402
import artgen_preset  # noqa: E402
import artgen_providers  # noqa: E402
import artgen_service  # noqa: E402
import artgen_setup  # noqa: E402
import artgen_store  # noqa: E402
from artgen_comfyui import LOCAL_HOSTS  # noqa: E402
from artgen_generators import Cancelled, GenerationError, GeneratorState  # noqa: E402

SUBJECT_ENV = artgen_ci.SUBJECT_ENV
APP_ENV = artgen_ci.APP_ENV
MAX_SUBJECT = 200
# The CI writes at most this much of an entry into the file (docs/ci.md of BagiEngineSite); the subject is cut much shorter, as a
# prompt holds little and the body of an entry is longer than a line
MAX_FILE_BYTES = 64 * 1024
MAX_FILE_SUBJECT = artgen_ci.MAX_FILE_SUBJECT
MIN_COUNT = artgen_ci.MIN_COUNT
# A run of the CI is picked from later, so it may hold more of one subject than a run of the editor: it is split into service runs
MAX_CI_COUNT = artgen_ci.MAX_CI_COUNT
MAX_PICTURES = artgen_ci.MAX_PICTURES
# A picture that fails is made again, then left out: the CI hands on nothing of a failed step, so one picture must not cost the rest
ATTEMPTS = 2
# This many left out in a row means the generator is broken, and the run ends with what it has
MAX_LOST_IN_A_ROW = 3
BATCH_MARK = "subjects:"
# A name is the file stem and, with `_<n>`, the sprite's name
BATCH_LINE = re.compile(rf"(?:-\s+)?({artgen_ci.OBJECT_NAME})(?:\s+\[([A-Za-z0-9_-]{{1,64}})\])?\s*:\s*(\S.*)")
SKETCHES = "artgen/sketches"
CI_OUT = artgen_ci.CI_OUT
EXIT_OK = 0
EXIT_FAILED = 1
EXIT_REFUSED = 2
EXIT_CANCELLED = 130
# A caller reads it from the output to tell a waiting run from a working one
WAITING_LINE = "waiting for the GPU: another art job of this machine uses it"


class Refusal(Exception):
    """A request that is wrong before anything runs (exit 2)."""


def subject_of(environ):
    """The subject of the run, stripped; a Refusal unless it is one non-empty line of at most MAX_SUBJECT characters."""
    value = environ.get(SUBJECT_ENV)
    if value is None or not value.strip():
        raise Refusal(f"{SUBJECT_ENV} is not set or is empty: the subject of the pictures is needed")
    value = value.strip()
    if any(unicodedata.category(char) == "Cc" for char in value):
        raise Refusal(f"{SUBJECT_ENV} must be one line without control characters")
    if len(value) > MAX_SUBJECT:
        raise Refusal(f"{SUBJECT_ENV} is {len(value)} characters, at most {MAX_SUBJECT}")
    return value


def app_of(environ):
    """The project an `--any-app` run is for; a Refusal for a missing or bad name."""
    value = environ.get(APP_ENV) or ""
    if not artgen_store.is_app_name(value):
        raise Refusal(f"{APP_ENV} must name the project: 1 to 40 of A-Z a-z 0-9 _ -, the first a letter or a digit, no Windows "
                      f"device and not '{artgen_store.INBOX}', not {value!r}")
    return value


def read_subject_file(path, max_order_bytes=MAX_FILE_BYTES):
    """The text of a subject file as it is written (UTF-8, a BOM dropped); a Refusal for a file that cannot be read or holds no text.
    A plain subject is at most MAX_FILE_BYTES, an order at most `max_order_bytes`."""
    largest = max(MAX_FILE_BYTES, max_order_bytes)
    try:
        with open(path, "rb") as file:
            raw = file.read(largest + 1)
    except OSError as error:
        raise Refusal(f"--subject-file {path} cannot be read: {error.strerror or error}") from error
    if len(raw) > largest:
        raise Refusal(f"--subject-file {path} is over {largest} bytes")
    try:
        text = raw.decode("utf-8-sig")
    except UnicodeDecodeError as error:
        raise Refusal(f"--subject-file {path} is not UTF-8 text ({error.reason} at byte {error.start})") from error
    limit = max_order_bytes if artgen_order.is_order(text) else MAX_FILE_BYTES
    if len(raw) > limit:
        raise Refusal(f"--subject-file {path} is over {limit} bytes")
    if "\0" in text:
        raise Refusal(f"--subject-file {path} holds a NUL character")
    if any(unicodedata.category(char) == "Cc" and char not in "\t\r\n" for char in text):
        raise Refusal(f"--subject-file {path} holds a control character")
    if not text.strip():
        raise Refusal(f"--subject-file {path} is empty: the subject of the pictures is needed")
    return text


def batch_of(text):
    """The objects of a subject text with a `subjects:` line as a list of Item, None without one; a Refusal for a line after it that
    is no object, a name twice (without case: a file system may not tell them apart), a text too long or an empty list."""
    lines = [line.strip() for line in text.splitlines()]
    marks = [index for index, line in enumerate(lines) if line.lower() == BATCH_MARK]
    if not marks:
        return None
    items, seen = [], set()
    for line in lines[marks[0] + 1:]:
        if not line or line.startswith("#"):
            continue
        match = BATCH_LINE.fullmatch(line)
        if not match:
            raise Refusal(f"after `{BATCH_MARK}` a line must be `- name: text` or `- name [preset]: text`, not {line!r}")
        name, preset, words = match.groups()
        try:
            artgen_ci.add_item(items, seen, name, preset or "", " ".join(words.split()))
        except ValueError as error:
            raise Refusal(str(error)) from error
    if not items:
        raise Refusal(f"no object is listed after `{BATCH_MARK}`")
    return items


def one_line(text):
    """A subject text as `(subject, characters before the cut)`: whitespace of every kind made one space, cut to MAX_FILE_SUBJECT at
    the last space."""
    text = " ".join(text.split())
    if len(text) <= MAX_FILE_SUBJECT:
        return text, len(text)
    space = text.rfind(" ", 0, MAX_FILE_SUBJECT + 1)
    return (text[:space] if space > 0 else text[:MAX_FILE_SUBJECT]).rstrip(), len(text)


def subject_from_file(path):
    """`one_line` of a subject file."""
    return one_line(read_subject_file(path))


def count_of(text):
    """`--count` as the CI hands it over, plain text: an integer from MIN_COUNT to MAX_CI_COUNT."""
    try:
        return artgen_ci.count_value(text)
    except ValueError as error:
        raise Refusal(f"--count {error}") from error


def preset_of(app_root, name):
    """The app's (or an engine starter) preset by name; a Refusal for a bad name, a broken file or a paid provider."""
    if not artgen_preset.PRESET_NAME.match(name or ""):
        raise Refusal(f"--preset must be a preset name of 1 to 64 of A-Z a-z 0-9 _ -, not {name!r}")
    try:
        preset = artgen_preset.find_preset(name, app_root)
    except artgen_preset.PresetError as error:
        raise Refusal(str(error)) from error
    if not artgen_providers.spec_of(preset.provider, name).capabilities.local_setup:
        raise Refusal(f"the preset '{name}' is for the paid provider '{preset.provider}': a paid provider cannot run from the CI")
    return preset


def check_folder(folder):
    """A folder that holds anything is another run's: refused, never written into."""
    if folder.exists() and (not folder.is_dir() or any(folder.iterdir())):
        raise Refusal(f"{folder} is not empty: a run's folder is its own")


ComfyUIProbe = namedtuple("ComfyUIProbe", "state reason url root")


def comfyui_status(args):
    """What ComfyUI says of itself (`ComfyUIGenerator.status()` from `make_providers`), with the address asked and the local install root; the tests' seam."""
    generator = artgen_providers.make_providers("comfyui", args.url).get("comfyui")
    status = generator.status()
    return ComfyUIProbe(status.state, status.reason, generator.url, generator.install_root)


def _is_local(url):
    return urllib.parse.urlparse(url).hostname in LOCAL_HOSTS


def _cannot_use(probe):
    """The line the person needs when ComfyUI is not there and this run cannot make it so."""
    if probe.state == GeneratorState.NOT_INSTALLED:
        why = (f"is not installed or lacks a model ({probe.reason}): the machine labelled comfyui must have it installed "
               f"(tools/artgen/artgen_setup.py install; this job starts and stops it, never installs)")
    elif not _is_local(probe.url):
        why = f"at {probe.url} does not answer: only a ComfyUI on this machine is started by the job"
    else:
        why = f"is not running ({probe.reason})"
    return f"error: ComfyUI {why}"


def bring_up(args, owned):
    """Makes ComfyUI ready for the run; True when it is. `owned` (a list) gets the install root of a ComfyUI this run must stop:
    one it starts, or a leftover of a killed job (its pid file is ours, `LocalSetup.started_here`). One started by hand is only used.
    Never installs; a start that fails is the reason, with the log named by the SetupError."""
    probe = comfyui_status(args)
    local = _is_local(probe.url)
    root = Path(probe.root) if probe.root else None
    leftover = (local and root is not None and probe.state != GeneratorState.NOT_RUNNING
                and artgen_setup.LocalSetup(probe.url, root).started_here())
    if leftover:
        owned.append(root)
        print("ComfyUI is up from an earlier job: using it and stopping it after", flush=True)
    elif local and root is not None and probe.state == GeneratorState.NOT_RUNNING:
        owned.append(root)  # before `start`: a Ctrl+C or a timeout in it leaves the process and its pid file
        try:
            pid = artgen_setup.start(root, probe.url)
        except artgen_setup.SetupError as error:
            if not (root / artgen_setup.PID_FILE).is_file():  # the process is gone, nothing of ours is left
                owned.clear()
            print(f"error: ComfyUI could not be started: {error}", file=sys.stderr)
            return False
        if pid is None:  # it answered after all: not ours
            owned.clear()
        else:
            print(f"ComfyUI was not running: started it (pid {pid}), it is stopped when the job ends", flush=True)
        probe = comfyui_status(args)
    if probe.state != GeneratorState.READY:
        print(_cannot_use(probe), file=sys.stderr)
        return False
    return True


def take_down(args, owned):
    """Stops what `bring_up` took responsibility for, whatever way the run ended."""
    for root in owned:
        if args.keep_comfyui:
            artgen_setup.keep(root)  # a lease an agent armed on a leftover must not end it behind this "keep"
            print("ComfyUI left running (--keep-comfyui)", flush=True)
        elif artgen_setup.stop(root):
            print("stopped the ComfyUI this job started", flush=True)
        else:
            print("the ComfyUI of this job is already gone: nothing to stop", flush=True)


def requests_of(args, items, count, presets, folder):
    """The service runs of the objects: at most MAX_COUNT pictures each, seeds consecutive over the whole run, so that no two
    pictures of it share one (the Accept of the picks tells them apart by it)."""
    app_root = args.source_root
    plain = len(items) == 1 and not items[0].name and count <= artgen_service.MAX_COUNT
    seed = args.seed
    if seed is None and not plain:
        seed = random.randrange(artgen_service.SEED_RANGE)
    blender = artgen_blender.find_blender(args.blender)
    requests = []
    for item in items:
        preset = presets[item.preset]
        sketch = f"{SKETCHES}/{item.name}.png"
        reference = None
        if app_root and item.name and preset.kind == artgen_preset.KIND_IMAGE and (app_root / sketch).is_file():
            reference = {"mode": "structure", "image": sketch}
        for first in range(0, count, artgen_service.MAX_COUNT):
            size = min(count - first, artgen_service.MAX_COUNT)
            requests.append(artgen_service.Request(preset, item.text, size, seed, folder, item.name, reference, app_root,
                                                   extra=None if plain else 0, blender_program=blender, app=args.app))
            if seed is not None:
                seed += size
    return requests


def models_run(items, presets):
    """True when the objects are 3D models; a Refusal when only some of them are, since the two kinds hand on different files."""
    models = [presets[item.preset].kind == artgen_preset.KIND_MODEL for item in items]
    if any(models) and not all(models):
        raise Refusal("a run makes either 3D models or pictures and sounds, not both: order them in two runs")
    return all(models)


class CancelFile:
    """The cancel of a run, asked like a threading.Event (`is_set`): set from the moment the file `path` exists, never without a path."""

    def __init__(self, path):
        self.path = path
        self._set = False

    def is_set(self):
        self._set = self._set or (bool(self.path) and os.path.exists(self.path))
        return self._set


def cancelled():
    print("cancelled", file=sys.stderr)
    return EXIT_CANCELLED


def run(args, requests):
    planned = sum(request.count for request in requests)
    made = failing = lost = lost_in_a_row = 0
    before = 0  # pictures of the requests already over

    def progress(event):
        nonlocal made, failing, lost_in_a_row
        if event["kind"] == "image":
            made += 1
            lost_in_a_row = 0
            failing += event.get("checks", {}).get("passed") is False
            # `count` of an event grows past its request's by the extra images of that run
            total = planned + max(0, event["count"] - request.count)
            print(f"[{before + event['image'] + 1}/{total}] {Path(event['path']).name}", flush=True)

    def on_error(seed, attempt, error):
        nonlocal lost, lost_in_a_row
        if attempt < ATTEMPTS:
            print(f"warning: seed {seed} failed, trying again: {error}", file=sys.stderr, flush=True)
            return True
        lost += 1
        lost_in_a_row += 1
        print(f"warning: seed {seed} is left out after {attempt} attempts: {error}", file=sys.stderr, flush=True)
        if lost_in_a_row >= MAX_LOST_IN_A_ROW:
            raise GenerationError(f"{lost_in_a_row} pictures in a row failed")
        return False

    try:
        for request in requests:
            if args.cancel.is_set():
                return cancelled()
            artgen_service.generate(request, artgen.generator_for(args, request.preset.provider), progress, args.cancel,
                                    on_error=on_error)
            before = made
    except (KeyboardInterrupt, Cancelled):
        return cancelled()
    except (artgen_preset.PresetError, artgen_service.RequestError, GenerationError) as error:
        print(f"error: {error}", file=sys.stderr)
        if not made:
            return EXIT_FAILED
        print(f"the run ended early: handing on what it made, {made} of {planned} planned", flush=True)
    if not made:
        print("error: no image was made", file=sys.stderr)
        return EXIT_FAILED
    left_out = f", {lost} left out after errors" if lost else ""
    print(f"made {made} images, {made - failing} pass their checks{left_out}", flush=True)
    return cancelled() if args.cancel.is_set() else EXIT_OK


def generate_into(args, items, count, presets, destination):
    """ComfyUI brought up, the service runs into the folder `destination()` answers, ComfyUI taken down; the exit code.
    `destination` is asked only once the generator is there, so a run that cannot start leaves no folder."""
    owned = []
    try:
        if args.generator == "comfyui" and not bring_up(args, owned):
            return EXIT_FAILED
        if args.cancel.is_set():
            return cancelled()
        return run(args, requests_of(args, items, count, presets, destination()))
    except KeyboardInterrupt:
        return cancelled()
    finally:
        take_down(args, owned)


def drop_raw_files(folder):
    """Removes the generator's file of every model of `folder` whose cleanup passed: it is the heavy one and the store is never
    pruned. A failed cleanup keeps it, as does a model the run ended on before its record was written."""
    for raw in folder.rglob(f"*{artgen_service.RAW_SUFFIX}"):
        record = raw.with_name(raw.name[:-len(artgen_service.RAW_SUFFIX)] + artgen_service.PROVENANCE_SUFFIX)
        if not record.is_file():
            continue
        try:
            if json.loads(record.read_text(encoding="utf-8")).get("cleanup", {}).get("ok") is True:
                raw.unlink()
        except (OSError, ValueError) as error:
            print(f"warning: {raw} stays: {error}", file=sys.stderr)


def told(stage):
    """The `tell` of a stage that is not what the job's percent counts: the CI reads it from lines that start `[k/n]`."""
    return lambda line: print(f"{stage}: {line}", flush=True)


def unless_cancelled(tell, cancel):
    """`tell` that ends the work it reports on once `cancel` is set. By KeyboardInterrupt, which stops the running Blender and which
    no `except Exception` on the way swallows."""

    def tell_unless_cancelled(line):
        tell(line)
        if cancel.is_set():
            raise KeyboardInterrupt

    return tell_unless_cancelled


def hand_on_models(store, pictures, tell_picture, blender=None, cancel=None):
    """The three folders of a model run from its store folder; the exit code. `tell_picture` prints the progress lines of the
    pictures as they are to reach the CI."""
    cancel = cancel or CancelFile(None)
    if cancel.is_set():
        return cancelled()
    try:
        answer = artgen_ci_models.hand_on(store, pictures, artgen_blender.find_blender(blender),
                                          unless_cancelled(tell_picture, cancel), unless_cancelled(told("scene"), cancel))
    except KeyboardInterrupt:
        return cancelled()
    if cancel.is_set():
        return cancelled()
    if answer["error"]:
        print(f"error: {answer['error']}", file=sys.stderr)
        return EXIT_FAILED
    print(f"handing on {len(answer['made'])} pictures, the scene and the models; an Accept takes them from {store}", flush=True)
    for failure in answer["failed"]:
        print(f"warning: no picture of {failure['model']}: {failure['error']}", file=sys.stderr, flush=True)
    return EXIT_OK


def run_models(args, items, count, presets, pictures):
    stores = []

    def destination():
        stores.append(artgen_store.new_run_folder(args.app_root, name=args.app or None))
        print(f"the models are kept in {stores[0]}", flush=True)
        return stores[0]

    try:
        code = generate_into(args, items, count, presets, destination)
    finally:
        for store in stores:
            drop_raw_files(store)
    # Only now is ComfyUI's video memory free for Blender
    return hand_on_models(stores[0], pictures, told("pictures"), args.blender, args.cancel) if code == EXIT_OK else code


def order_of(args, text, held):
    """The order a subject file holds, written into a folder that becomes `args.source_root` and that `held` removes."""
    if not args.any_app:
        raise Refusal("this pipeline takes no order: only the engine's own does (--any-app)")
    try:
        order = artgen_order.parse_order(text)
        if order.app and order.app != args.app:
            raise Refusal(f"the order is written for the app '{order.app}' and {APP_ENV} names '{args.app}'")
        args.source_root = Path(held.enter_context(tempfile.TemporaryDirectory(prefix="artgen-order-")))
        artgen_order.materialise(order, args.source_root)
    except artgen_order.OrderError as error:
        raise Refusal(f"the order is refused: {error}") from error
    return order


def main(argv=None, environ=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--app-root", required=True, help="the app repository (its artgen/presets/)")
    parser.add_argument("--preset", required=True, help="a preset name of the app or the engine")
    parser.add_argument("--any-app", action="store_true", help=f"the engine's pipeline: the project is named by {APP_ENV}, the presets are the engine's or an order's")
    parser.add_argument("--count", required=True, help=f"{MIN_COUNT} to {MAX_CI_COUNT}, of each object")
    parser.add_argument("--subject-file", help=f"a UTF-8 file with the subject instead of {SUBJECT_ENV} (cut to {MAX_FILE_SUBJECT} characters, which the run says)")
    parser.add_argument("--seed", type=int)
    parser.add_argument("--out", help=f"the folder of the images (default <app root>/{CI_OUT}); a model run uses the two named after it too")
    parser.add_argument("--generator", default="comfyui", choices=["comfyui", "fake"])
    parser.add_argument("--url", help="the ComfyUI address (default: COMFYUI_URL, local.json, the local one)")
    parser.add_argument("--keep-comfyui", action="store_true", help="leave the ComfyUI this run started (or found left) running, also when `start --auto-stop` armed it")
    parser.add_argument("--blender", help="the Blender program of a model run (default: local.json, PATH, the standard places)")
    parser.add_argument("--cancel-file", help="end the run, also a waiting one, once this file exists (exit 130)")
    parser.add_argument("--max-order-bytes", type=int, default=MAX_FILE_BYTES,
                        help=f"the largest subject file that is an order (default {MAX_FILE_BYTES})")
    args = parser.parse_args(argv)
    with contextlib.ExitStack() as held:
        return step(args, os.environ if environ is None else environ, held)


def step(args, environ, held):
    """The job of the parsed arguments; the exit code. `held` keeps what must live until the run is over."""
    try:
        args.app = app_of(environ) if args.any_app else ""
        # Where the app's presets, sketches and references are read from: the checkout of --any-app is nobody's app
        args.source_root = None if args.any_app else Path(args.app_root)
        items = order = None
        if args.subject_file:
            text = read_subject_file(args.subject_file, args.max_order_bytes)
            if artgen_order.is_order(text):
                order = order_of(args, text, held)
                items = list(order.items)
                if args.seed is None:
                    args.seed = order.seed
            else:
                items = batch_of(text)
                if items is None:
                    subject, whole = one_line(text)
                    if len(subject) < whole:
                        print(f"subject cut: the text has {whole} characters, the first {len(subject)} are used", flush=True)
        else:
            subject = subject_of(environ)
        items = items or [artgen_ci.Item("", "", subject)]
        count = count_of(args.count)
        if len(items) * count > MAX_PICTURES:
            raise Refusal(f"{len(items)} objects of {count} pictures are more than the {MAX_PICTURES} a run may hold")
        presets = {"": preset_of(args.source_root, order.preset if order else args.preset)}
        presets.update({item.preset: preset_of(args.source_root, item.preset) for item in items if item.preset})
        folder = Path(args.out) if args.out else Path(args.app_root).joinpath(*CI_OUT.split("/"))
        models = models_run(items, presets)
        if models and artgen_blender.find_blender(args.blender) is None:
            raise Refusal(f"a run of 3D models needs Blender and none is found: install it or set "
                          f"\"{artgen_blender.BLENDER_SETTING}\" in tools/artgen/local.json")
        # The pipeline of an app with a model preset, and the engine's, declare the scene and the models for every run of them
        beside = []
        if models or args.any_app or artgen_ci.model_presets(args.app_root):
            beside = [artgen_ci_models.scene_folder(folder), artgen_ci_models.models_folder(folder)]
        for each in (folder, *beside):
            check_folder(each)
    except Refusal as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_REFUSED
    args.cancel = CancelFile(args.cancel_file)
    lock = artgen_gpu_lock.FileLock(artgen_gpu_lock.gpu_lock_path())
    held.callback(lock.release)
    try:
        if not lock.acquire(args.cancel, on_wait=lambda: print(WAITING_LINE, flush=True)):
            return cancelled()
    except KeyboardInterrupt:
        return cancelled()
    except OSError as error:
        print(f"error: the GPU lock {lock.path} cannot be taken: {error}", file=sys.stderr)
        return EXIT_FAILED
    try:
        for each in (folder, *beside):
            check_folder(each)  # again: a run given the same folders may have filled them while this one waited
    except Refusal as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_REFUSED
    if args.app:
        print(f"for the app {args.app}", flush=True)
    if order:
        print(f"an order: its preset '{order.preset}' replaces --preset {args.preset}", flush=True)
    if models:
        return run_models(args, items, count, presets, folder)
    code = generate_into(args, items, count, presets, lambda: folder)
    if code == EXIT_OK:
        for each in beside:
            artgen_ci_models.write_none(each, "this run made no 3D model")
    return code


if __name__ == "__main__":
    sys.exit(main())
