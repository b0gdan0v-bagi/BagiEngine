#!/usr/bin/env python3
"""
The generation step of a game's `artgen` CI pipeline (tools/artgen/ci/CLAUDE.md). Standard library only.

    ARTGEN_SUBJECT="a white knight" python3 tools/artgen/ci_generate.py --game-root . --preset <name> --count 4
                                          [--seed N] [--out <folder>] [--generator comfyui|fake] [--url URL]

The subject comes from the environment only: the pipeline puts a person's free text there (`env = { ARTGEN_SUBJECT = ... }`), and
a command line would need quoting that a shell is not asked to do. It is a single line of at most MAX_SUBJECT characters. `--count`
is read here (1 to 16), as the CI hands it over as plain text, and the preset is a name the game (or the engine's starters) has.

Exit codes: 0 done (a failed check of a picture is data, not an error), 1 the run could not be made (ComfyUI not running or not
installed, a generator error, no image), 2 a refusal before anything ran (bad subject, count, preset or folder, a paid preset; nothing
is written), 130 cancelled.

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
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import artgen  # noqa: E402
import artgen_preset  # noqa: E402
import artgen_providers  # noqa: E402
import artgen_service  # noqa: E402
from artgen_generators import Cancelled, GenerationError  # noqa: E402

SUBJECT_ENV = "ARTGEN_SUBJECT"
MAX_SUBJECT = 200
MIN_COUNT = 1
# The folder of a run, `/`-separated as a pipeline's `artifacts` path writes it
CI_OUT = "artgen/out/ci"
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


def generator_ready(args):
    """Asks ComfyUI (`artgen.py status`) before anything is written; False, with the line the person needs, when it is not."""
    url = ["--url", args.url] if args.url else []
    code = artgen.main(["status", "--generator", args.generator] + url)
    if code == artgen.EXIT_OK:
        return True
    reason = "is not installed" if code == artgen.EXIT_NOT_INSTALLED else "is not running"
    print(f"error: ComfyUI {reason} on this machine: the machine labelled comfyui must have it set up and running "
          f"(tools/artgen/artgen_setup.py)", file=sys.stderr)
    return False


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
    if not generator_ready(args):
        return EXIT_FAILED
    return run(args, subject, count, preset, folder)


if __name__ == "__main__":
    sys.exit(main())
