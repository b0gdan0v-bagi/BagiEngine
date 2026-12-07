#!/usr/bin/env python3
"""
The art generation service on the command line (tools/artgen/CLAUDE.md). Standard library only.

    python3 tools/artgen/artgen.py status   [--provider NAME] [--generator comfyui|fake] [--url URL] [--json]
    python3 tools/artgen/artgen.py presets  --game-root <game repository> [--json]
    python3 tools/artgen/artgen.py generate --game-root <game repository> --preset <name or file> --subject "white knight"
                                            [--count 4] [--seed N] [--out <folder>] [--name <stem>] [--json]
                                            [--min-pass N] [--extra N] [--max-cost USD]
                                            [--reference-image <path> [--reference-mode init] [--reference-weight 0.4]]
    python3 tools/artgen/artgen.py check    <png>... [--preset <name or file> [--game-root <game repository>]] [--json]
    python3 tools/artgen/artgen.py pipeline --game-root <game repository> [--engine-dir engine] [--name artgen] [--title T]
                                            [--check <pipelines.toml>]

`check` runs the cut-out checks (artgen_checks.py) on files already on disk: exit 0 when every file passes or has no alpha
channel, 1 when one fails or cannot be read, 2 for a file or preset that cannot be opened.

`pipeline` prints the pipeline block `artgen` of a game's pipelines.toml from the game's own ComfyUI presets (tools/artgen/ci/CLAUDE.md;
`--title` names the game, the folder's name by default); with `--check FILE` it says instead what of the file no longer fits the
presets or ci_generate.py, one line each (exit 1), or `ok` (exit 0), and exits 77 below Python 3.11 (reading TOML needs `tomllib`).

`generate` makes up to `--extra` more images (on the next seeds) while fewer than `--min-pass` pass their checks; both default to
the preset's `regenerate`, and a run still short at the limit exits 0 (the verdicts are in the provenance).

`status` is of one provider (default `comfyui`). For `comfyui` it exits 0 when the generator is ready, 1 when it is installed but
not running or not ready, 2 when it is not installed (the editor offers setup then: entry `artgen-setup-pipelines`); for another
provider 0 when ready, else 1.

`generate` runs on the provider of its preset (`--generator fake` stands for every one) and writes `<stem>_<seed>.png` and its
`<stem>_<seed>.artgen.json` (the provenance) per image into `--out` (default `<game root>/artgen/out`); Ctrl+C cancels the
run on the generator and keeps the images already written. A paid provider says the price before the first call and what was spent
at the end, within the limits of artgen_spend.py (`--max-cost` can only lower the run's); there the first Ctrl+C waits for the call
in flight and keeps its image, a second abandons it.
"""

import argparse
import contextlib
import json
import signal
import sys
import threading
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import artgen_checks  # noqa: E402
import artgen_ci  # noqa: E402
import artgen_preset  # noqa: E402
import artgen_providers  # noqa: E402
import artgen_service  # noqa: E402
import artgen_spend  # noqa: E402
from artgen_generators import Cancelled, GenerationError, GeneratorState  # noqa: E402

EXIT_OK = 0
EXIT_FAILED = 1
EXIT_NOT_INSTALLED = 2
EXIT_USAGE = 2  # `check`: a file or a preset that cannot be read
EXIT_CANCELLED = 130
EXIT_SKIPPED = 77  # the convention of the tests: this machine cannot run it
DEFAULT_REFERENCE_MODE = "init"


def generator_for(args, provider):
    generator = artgen_providers.make_providers(args.generator, args.url).get(provider)
    if generator is None:
        raise artgen_service.RequestError(f"no generator for the provider '{provider}'")
    return generator


def cmd_status(args):
    artgen_providers.spec_of(args.provider, "--provider")
    generator = generator_for(args, args.provider)
    status = generator.status()
    if args.json:
        print(json.dumps(status.to_json(), indent=2))
    else:
        print(f"{generator.name}: {status.state}" + (f" ({status.reason})" if status.reason else ""))
    if status.state == GeneratorState.READY:
        return EXIT_OK
    # Only a local provider has an install to be missing, and the editor and the skill read this code of it
    not_installed = args.provider == artgen_preset.DEFAULT_PROVIDER and status.state == GeneratorState.NOT_INSTALLED
    return EXIT_NOT_INSTALLED if not_installed else EXIT_FAILED


def cmd_presets(args):
    found = artgen_preset.find_presets(args.game_root)
    if args.json:
        print(json.dumps({
            name: ({"error": str(p), "source": getattr(p, "source", None)} if isinstance(p, Exception) else
                   {"title": p.title, "source": p.source, "provider": p.provider, "workflow": p.workflow.name if p.workflow else None,
                    "size": [p.width, p.height] if p.width else None})
            for name, p in found.items()
        }, indent=2))
    else:
        if not found:
            print(f"no presets in {Path(args.game_root) / 'artgen' / 'presets'}")
        for name, preset in found.items():
            if isinstance(preset, Exception):
                print(f"{name}: BROKEN: {preset}")
            else:
                made_by = f"{preset.provider}, {preset.workflow.name}" if preset.workflow else preset.provider
                print(f"{name}: {preset.title} ({made_by}, {preset.source})")
    return EXIT_FAILED if any(isinstance(p, Exception) for p in found.values()) else EXIT_OK


def load_named_preset(game_root, preset):
    path = Path(preset)
    if path.suffix == ".json":
        return artgen_preset.load_preset(path, game_root)
    return artgen_preset.find_preset(preset, game_root)


def reference_of_args(args):
    """The request's reference from the flags: the image alone means `init`, the weight is left to the mode's default."""
    if args.reference_image is None:
        if args.reference_mode or args.reference_weight is not None:
            raise artgen_service.RequestError("--reference-mode and --reference-weight need --reference-image")
        return None
    reference = {"mode": args.reference_mode or DEFAULT_REFERENCE_MODE, "image": args.reference_image}
    if args.reference_weight is not None:
        reference["weight"] = args.reference_weight
    return reference


@contextlib.contextmanager
def soft_interrupt(cancel):
    """Yields what a paid run calls to change Ctrl+C: the first then sets `cancel`, so the call in flight, which is paid for either
    way, is awaited; the second interrupts as usual."""
    usual = signal.getsignal(signal.SIGINT)

    def ask_to_cancel(signum, frame):
        signal.signal(signal.SIGINT, usual)
        cancel.set()
        print("cancelling after the paid call in flight (Ctrl+C again abandons it, charged at the estimate)", file=sys.stderr, flush=True)

    try:
        yield lambda: signal.signal(signal.SIGINT, ask_to_cancel)
    finally:
        if signal.getsignal(signal.SIGINT) is ask_to_cancel:
            signal.signal(signal.SIGINT, usual)


def cmd_generate(args):
    preset = load_named_preset(args.game_root, args.preset)
    out_dir = Path(args.out) if args.out else Path(args.game_root) / "artgen" / "out"
    request = artgen_service.Request(
        preset, args.subject, args.count, args.seed, out_dir, args.name, reference_of_args(args), Path(args.game_root),
        min_pass=args.min_pass, extra=args.extra, max_cost=args.max_cost,
    )
    cancel = threading.Event()

    def progress(event):
        if event["kind"] == artgen_spend.ESTIMATE_EVENT:
            wait_for_paid_calls()
        if args.json:
            print(json.dumps(event), flush=True)
        elif event["kind"] == "image":
            print(f"[{event['image'] + 1}/{event['count']}] {event['path']}" + (" (extra)" if event.get("extra") else ""), flush=True)
        elif event["kind"] == "step" and (event["step"] == event["steps"] or event["step"] == 1):
            print(f"[{event['image'] + 1}/{event['count']}] seed {event['seed']}: step {event['step']}/{event['steps']}", flush=True)
        elif artgen_spend.describe(event):
            print(artgen_spend.describe(event), flush=True)

    try:
        with soft_interrupt(cancel) as wait_for_paid_calls:
            results = artgen_service.generate(request, generator_for(args, preset.provider), progress, cancel)
    except KeyboardInterrupt:
        cancel.set()
        print("cancelled", file=sys.stderr)
        return EXIT_CANCELLED
    except Cancelled:
        print("cancelled", file=sys.stderr)
        return EXIT_CANCELLED
    passing = artgen_service.count_passing(results)
    if args.json:
        images = [{"path": str(r.path), "provenance": str(r.provenance_path), "seed": r.seed, "extra": r.extra,
                   "passed": r.provenance.get("checks", {}).get("passed")} for r in results]
        print(json.dumps({"kind": "done", "images": images, "passing": passing}))
    else:
        wanted, _ = artgen_service.regeneration_of(request)
        if passing < wanted:
            print(f"only {passing} of the {wanted} wanted images pass their checks", flush=True)
    return EXIT_OK


def cmd_pipeline(args):
    if args.check:
        if sys.version_info < (3, 11):
            print("skipped: reading pipelines.toml needs Python 3.11")
            return EXIT_SKIPPED
        problems = artgen_ci.check(args.check, args.game_root, args.engine_dir, args.name)
        print("\n".join(problems) if problems else "ok")
        return EXIT_FAILED if problems else EXIT_OK
    print(artgen_ci.block(args.game_root, args.engine_dir, args.name, args.title), end="")
    return EXIT_OK


def check_line(path, verdict):
    if verdict is None:
        return f"{path}: not applicable (no alpha channel)"
    if verdict["passed"] is None:
        return f"{path}: cannot be read: {verdict['error']}"
    return f"{path}: passed" if verdict["passed"] else f"{path}: FAILED {', '.join(verdict['failed'])}"


def cmd_check(args):
    """The verdict of each PNG with the thresholds of the named preset (the defaults when it names none, or has the checks off: the
    person asked for them here). A picture that cannot be read counts as a failure, one without alpha does not."""
    thresholds = None
    if args.preset:
        thresholds = load_named_preset(args.game_root, args.preset).checks
    results = []
    for name in args.png:
        try:
            data = Path(name).read_bytes()
        except OSError as error:
            print(f"error: {error}", file=sys.stderr)
            return EXIT_USAGE
        results.append((name, artgen_checks.check_png(data, thresholds)))
    if args.json:
        print(json.dumps([{"path": name, "checks": verdict} for name, verdict in results], indent=2))
    else:
        for name, verdict in results:
            print(check_line(name, verdict))
    return EXIT_FAILED if any(v is not None and not v["passed"] for _, v in results) else EXIT_OK


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    for name in ("status", "presets", "generate"):
        p = sub.add_parser(name)
        p.add_argument("--json", action="store_true")
        if name == "status":
            p.add_argument("--provider", default=artgen_preset.DEFAULT_PROVIDER, help=f"the provider asked (default {artgen_preset.DEFAULT_PROVIDER})")
        if name != "presets":
            p.add_argument("--generator", default="comfyui", choices=["comfyui", "fake"])
            p.add_argument("--url", help="the ComfyUI address (default: COMFYUI_URL, local.json, the local one)")
        if name != "status":
            p.add_argument("--game-root", required=True, help="the game repository (its artgen/presets/)")
        if name == "generate":
            p.add_argument("--preset", required=True, help="a preset name of the game, or a .json file")
            p.add_argument("--subject", required=True)
            p.add_argument("--count", type=int, default=4)
            p.add_argument("--seed", type=int)
            p.add_argument("--out")
            p.add_argument("--name", default="")
            p.add_argument("--min-pass", type=int, help="how many images must pass their checks (default: the preset's regenerate.minPass, else --count)")
            p.add_argument("--extra", type=int, help="the most extra images made when too few pass (default: the preset's regenerate.extra, else 0)")
            p.add_argument("--max-cost", type=float, help="the most USD this run may spend on a paid provider (only lowers spendLimitPerRun)")
            p.add_argument("--reference-image", help="a picture to start from: under the game root, or an absolute path")
            p.add_argument("--reference-mode", help=f"how the picture is used (default {DEFAULT_REFERENCE_MODE})")
            p.add_argument("--reference-weight", type=float, help="how strongly the picture holds, above 0 and below 1 (higher keeps more)")
    check = sub.add_parser("check", help="run the checks of a cut-out on PNG files")
    check.add_argument("png", nargs="+")
    check.add_argument("--preset", help="a preset name or .json file whose thresholds are used (default: the defaults)")
    check.add_argument("--game-root", help="the game repository, to find the preset")
    check.add_argument("--json", action="store_true")
    pipeline = sub.add_parser("pipeline", help="print or check the artgen block of a game's pipelines.toml")
    pipeline.add_argument("--game-root", required=True, help="the game repository (its artgen/presets/)")
    pipeline.add_argument("--engine-dir", default="engine", help="where the game's CI steps find the engine (default engine)")
    pipeline.add_argument("--name", default="artgen", help="the pipeline's name in pipelines.toml (default artgen)")
    pipeline.add_argument("--title", help="the game's name in the pipeline's title (default: the game folder's name)")
    pipeline.add_argument("--check", metavar="FILE", help="check this pipelines.toml against the presets instead of printing the block")
    args = parser.parse_args(argv)
    try:
        commands = {"status": cmd_status, "presets": cmd_presets, "generate": cmd_generate, "check": cmd_check, "pipeline": cmd_pipeline}
        return commands[args.command](args)
    except (artgen_preset.PresetError, artgen_service.RequestError, GenerationError, artgen_ci.PipelineError) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_USAGE if args.command == "check" else EXIT_FAILED


if __name__ == "__main__":
    sys.exit(main())
