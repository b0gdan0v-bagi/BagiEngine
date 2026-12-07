#!/usr/bin/env python3
"""
The generation step of a game's `artgen` CI pipeline (tools/artgen/ci/CLAUDE.md). Standard library only.

    ARTGEN_SUBJECT="a white knight" python3 tools/artgen/ci_generate.py --game-root . --preset <name> --count 4
                                          [--seed N] [--out <folder>] [--generator comfyui|fake] [--url URL]

The subject comes from the environment only: the pipeline puts a person's free text there (`env = { ARTGEN_SUBJECT = ... }`), and
a command line would need quoting that a shell is not asked to do. It is a single line of at most MAX_SUBJECT characters. `--count`
is read here (1 to 16), as the CI hands it over as plain text, and the preset is a name the game (or the engine's starters) has.

Exit codes: 0 done (a failed check of a picture is data, not an error), 1 the run could not be made (ComfyUI not installed, not
reachable or not started, a generator error, no image), 2 a refusal before anything ran (bad subject, count, preset or folder, a paid
preset; nothing is written), 130 cancelled.

ComfyUI is brought up here and taken down after (`bring_up`): a local one that is installed but not running is started and stopped when
the run ends (a `finally`: success, failure, Ctrl+C; a CI cancel or timeout kills the step, so none runs, and the next run stops
what survived); one an earlier job left (its pid file is ours) is used and stopped too; one started by hand is used and
left. `--keep-comfyui` leaves what this run started and ends a lease on it (`artgen_setup.keep`); a job itself never arms one.
Nothing is ever installed from here.

A paid provider (one with no `local_setup`: Gemini) is refused whatever the generator: a page must not spend money, and the CI
machine holds no key. The images go to `CI_OUT` (default `<game root>/artgen/out/ci`), an empty or new folder: a run's folder is its
own, and it is what the pipeline's `artifacts` hands on. The progress is ninja-like lines `[k/n] <file name>`, one per finished image
(`n` grows by the extra images of a preset's `regenerate`), which the CI reads for its percent; no other line starts that way.
"""

import argparse
import os
import re
import sys
import threading
import unicodedata
import urllib.parse
from collections import namedtuple
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import artgen  # noqa: E402
import artgen_ci  # noqa: E402
import artgen_preset  # noqa: E402
import artgen_providers  # noqa: E402
import artgen_service  # noqa: E402
import artgen_setup  # noqa: E402
from artgen_comfyui import LOCAL_HOSTS  # noqa: E402
from artgen_generators import Cancelled, GenerationError, GeneratorState  # noqa: E402

SUBJECT_ENV = artgen_ci.SUBJECT_ENV
MAX_SUBJECT = 200
MIN_COUNT = 1
CI_OUT = artgen_ci.CI_OUT
EXIT_OK = 0
EXIT_FAILED = 1
EXIT_REFUSED = 2
EXIT_CANCELLED = 130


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


def count_of(text):
    """`--count` as the CI hands it over, plain text: an integer from MIN_COUNT to the service's most."""
    if not re.fullmatch(r"[0-9]{1,3}", text or ""):
        raise Refusal(f"--count must be a whole number from {MIN_COUNT} to {artgen_service.MAX_COUNT}, not {text!r}")
    value = int(text)
    if not MIN_COUNT <= value <= artgen_service.MAX_COUNT:
        raise Refusal(f"--count must be from {MIN_COUNT} to {artgen_service.MAX_COUNT}, not {value}")
    return value


def preset_of(game_root, name):
    """The game's (or an engine starter) preset by name; a Refusal for a bad name, a broken file or a paid provider."""
    if not artgen_preset.PRESET_NAME.match(name or ""):
        raise Refusal(f"--preset must be a preset name of 1 to 64 of A-Z a-z 0-9 _ -, not {name!r}")
    try:
        preset = artgen_preset.find_preset(name, game_root)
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


def run(args, subject, count, preset, folder):
    request = artgen_service.Request(preset, subject, count, args.seed, folder, "", None, Path(args.game_root))
    cancel = threading.Event()

    def progress(event):
        if event["kind"] == "image":
            print(f"[{event['image'] + 1}/{event['count']}] {Path(event['path']).name}", flush=True)

    try:
        results = artgen_service.generate(request, artgen.generator_for(args, preset.provider), progress, cancel)
    except KeyboardInterrupt:
        cancel.set()
        print("cancelled", file=sys.stderr)
        return EXIT_CANCELLED
    except Cancelled:
        print("cancelled", file=sys.stderr)
        return EXIT_CANCELLED
    except (artgen_preset.PresetError, artgen_service.RequestError, GenerationError) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_FAILED
    if not results:
        print("error: no image was made", file=sys.stderr)
        return EXIT_FAILED
    print(f"made {len(results)} images, {artgen_service.count_passing(results)} pass their checks", flush=True)
    return EXIT_OK


def main(argv=None, environ=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--game-root", required=True, help="the game repository (its artgen/presets/)")
    parser.add_argument("--preset", required=True, help="a preset name of the game or the engine")
    parser.add_argument("--count", required=True, help=f"{MIN_COUNT} to {artgen_service.MAX_COUNT}")
    parser.add_argument("--seed", type=int)
    parser.add_argument("--out", help=f"the folder of the images (default <game root>/{CI_OUT})")
    parser.add_argument("--generator", default="comfyui", choices=["comfyui", "fake"])
    parser.add_argument("--url", help="the ComfyUI address (default: COMFYUI_URL, local.json, the local one)")
    parser.add_argument("--keep-comfyui", action="store_true", help="leave the ComfyUI this run started (or found left) running, also when `start --auto-stop` armed it")
    args = parser.parse_args(argv)
    try:
        subject = subject_of(os.environ if environ is None else environ)
        count = count_of(args.count)
        preset = preset_of(args.game_root, args.preset)
        folder = Path(args.out) if args.out else Path(args.game_root).joinpath(*CI_OUT.split("/"))
        check_folder(folder)
    except Refusal as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_REFUSED
    owned = []
    try:
        if args.generator == "comfyui" and not bring_up(args, owned):
            return EXIT_FAILED
        return run(args, subject, count, preset, folder)
    except KeyboardInterrupt:
        print("cancelled", file=sys.stderr)
        return EXIT_CANCELLED
    finally:
        take_down(args, owned)


if __name__ == "__main__":
    sys.exit(main())
