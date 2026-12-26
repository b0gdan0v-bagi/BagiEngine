#!/usr/bin/env python3
"""
The art generation service on the command line (tools/artgen/CLAUDE.md). Standard library only.

    python3 tools/artgen/artgen.py status   [--provider NAME] [--generator comfyui|fake] [--url URL] [--json]
    python3 tools/artgen/artgen.py presets  --app-root <app repository> [--json]
    python3 tools/artgen/artgen.py generate --app-root <app repository> --preset <name or file> --subject "white knight"
                                            [--count 4] [--seed N] [--out <folder>] [--name <stem>] [--json]
                                            [--min-pass N] [--extra N] [--max-cost USD]
                                            [--reference-image <path> [--reference-mode init] [--reference-weight 0.4]]
                                            [--engine <an app executable>] [--blender <Blender>]
    python3 tools/artgen/artgen.py clean    <in.glb> --out <out.glb> [--triangles N] [--collision-parts N] [--lods N]
                                            [--blender <Blender>] [--engine <an app executable>] [--json]
    python3 tools/artgen/artgen.py rig      <in.glb> --out <out.glb> [--blender <Blender>] [--engine <an app executable>] [--json]
    python3 tools/artgen/artgen.py views    <file.glb|folder> --out <folder> [--blender <Blender>]
    python3 tools/artgen/artgen.py scene    <folder> --out <file.blend> [--texture-size N] [--blender <Blender>]
    python3 tools/artgen/artgen.py check    <png|glb>... [--preset <name or file> [--app-root <app repository>]] [--json]
                                            [--engine <an app executable>]
    python3 tools/artgen/artgen.py pipeline --app-root <app repository> [--engine-dir engine] [--name artgen] [--title T]
                                            [--todo-tag TAG] [--check <pipelines.toml>]
    python3 tools/artgen/artgen.py pipeline --engine [--check <pipelines.toml>]
    python3 tools/artgen/artgen.py order    --app-root <app repository> --preset <name> (--subject "a red gem" | --subjects-file <file>)
                                            [--app NAME] [--out <file>]
    python3 tools/artgen/artgen.py accept   --ci-run <N> --app-root <app repository> [--exe <the app's Debug editor>]
                                            [--into <folder>] [--models <folder>] [--name a,b,c] [--replace] [--dry-run]
                                            [--bagi-ci <program>]
    python3 tools/artgen/artgen.py stock    <file.glb> --app-root <app repository> --name <name> --title <title> --author <author>
                                            --source <url> --licence CC0-1.0|CC-BY-3.0|CC-BY-4.0 [--exe <the app's Debug editor>]
                                            [--replace] [--dry-run] [--clean [--triangles N] [--collision-parts N] [--lods N] [--blender <Blender>]]
    python3 tools/artgen/artgen.py source   <file.glb|folder>... [--root <folder of your .blend files>] [--json]

`check` runs the cut-out checks (artgen_checks.py) on files already on disk: exit 0 when every file passes or has no alpha
channel, 1 when one fails or cannot be read, 2 for a file or preset that cannot be opened. A `.glb` is judged by the engine
program instead (tools/artgen/model3d/CLAUDE.md): `--engine`, else `engineProgram` of local.json, and exit 2 without one.

`clean` makes a `.glb` the engine takes out of a heavy or over-jointed one in headless Blender (tools/artgen/model3d/CLAUDE.md): it
says the triangles and joints before and after and the engine's verdict on the result (`not checked` without `--engine` or
`engineProgram`). Exit 0, 1 (the cleanup failed, or the engine refuses the result or gives no verdict), 2 (a refusal: no such file, not a `.glb`, no
Blender, `--out` the input, a bad `--triangles`, `--collision-parts` or `--lods`, `--lods` above 1 without an engine program). The
engine program then writes levels of detail into the result, its default count unless `--lods` says (1: none). A preset's `cleanup`
makes `generate` do the same to each model, with `--blender`.

`rig` gives a static humanoid `.glb` in a T or A pose a skeleton and the clips `idle` and `walk` in headless Blender
(tools/artgen/model3d/rig/CLAUDE.md): it says the joints, the clips and the engine's verdict, and warns of vertices the automatic
weights missed. Exit codes as `clean`; 1 also for a model that is refused as no such humanoid.

`views` makes a picture of four views of every model and `scene` one Blender scene of them all (tools/artgen/model3d/CLAUDE.md,
"Pictures of a model" and "A scene of a batch"): they are model3d/model_views.py and model3d/model_scene.py with their options and
exit codes.

`pipeline` prints the pipeline block `artgen` of an app's pipelines.toml from the app's own ComfyUI presets (tools/artgen/ci/CLAUDE.md;
`--title` names the app, the folder's name by default; an app with a model preset gets `artgen-folder` too, the run over a folder
of the inbox); with `--check FILE` it says instead what of the file no longer fits the presets or the pipelines' scripts, one line
each (exit 1), or `ok` (exit 0), and exits 77 below Python 3.11 (reading TOML needs `tomllib`).
`--todo-tag TAG` prints the todo form instead: the subject is free text or an open todo entry of the area `artgen` with that tag, read
from its file (`--subject-file`); a bad tag is an error (exit 1). With `--check` it demands the todo form with that tag; the check
holds either form without it.
`--engine` is the engine's own pipeline `artgen` instead, which any project orders from: it prints that block, and with `--check`
compares the file's pipeline with it key by key. It takes none of the app's options.

`order` writes the text by which the app orders from the engine's pipeline: its own presets, workflows, reference pictures and
sketches that the run needs, as one todo entry's body (tools/artgen/ci/order/CLAUDE.md). The text goes to `--out`, else to stdout;
what was made smaller to fit and the command that files the entry go to stderr. Exit 0, 2 (a refusal: nothing is written).

`accept` takes the picks marked in run N of the owner's CI (tools/artgen/ci/CLAUDE.md) into the app: `bagi-ci picks N --into <folder>`
(default `<app root>/artgen/out/ci-N`) downloads them, each gets a name (`<subject>_<n>`, or `--name a,b,c` in the order of the list)
and the app's own headless Debug editor (`--exe`) Accepts them: the files and the library entries are the editor's, to be reviewed
with git and committed by the person. A marked picture of a 3D model takes the model, from this machine's model store, or with
`--models <folder>` by its file name from a folder of them, and only unchanged. `--dry-run` downloads and lists, no editor starts.
Exit 0, 1 (a download, the editor or an Accept failed), 2 (a refusal: a bad name, no pick, a model that is not there or changed,
no `--exe`, no `bagi-ci`).

`stock` takes a model somebody else made into the app through the same Accept, with who made it in its provenance and, for a
CC-BY licence, a row in the app's THIRD_PARTY_NOTICES.md (tools/artgen/model3d/CLAUDE.md). `--dry-run` checks the fields, the
name and, with `--exe` or `engineProgram`, the file, and writes nothing. Exit 0, 1 (the editor or the Accept failed), 2 (a
refusal: a field, the licence, the name, the file, no `--exe`).

`source` says of each model where the `.blend` it was published from is and whether this machine has it unchanged
(tools/artgen/model3d/CLAUDE.md, "Live link"): a folder is every `.glb` under it but the generator's `*.raw.glb`. `--root` sets the
folder of your `.blend` files on this machine. Exit 0: every recorded source is there with its hash and its model is unchanged (a
model without a record fails only when it is named itself), 1 otherwise, 2 (a refusal: no such path, a file that is no `.glb`,
`--root` that is no folder, neither a path nor `--root`, a local.json that cannot be read).

`generate` makes up to `--extra` more images (on the next seeds) while fewer than `--min-pass` pass their checks; both default to
the preset's `regenerate`, and a run still short at the limit exits 0 (the verdicts are in the provenance).

`status` is of one provider (default `comfyui`). For `comfyui` it exits 0 when the generator is ready, 1 when it is installed but
not running or not ready, 2 when it is not installed (the editor offers setup then: entry `artgen-setup-pipelines`); for another
provider 0 when ready, else 1.

`generate` runs on the provider of its preset (`--generator fake` stands for every one) and writes `<stem>_<seed>.png` and its
`<stem>_<seed>.artgen.json` (the provenance) per image into `--out` (default `<app root>/artgen/out`); Ctrl+C cancels the
run on the generator and keeps the images already written. A paid provider says the price before the first call and what was spent
at the end, within the limits of artgen_spend.py (`--max-cost` can only lower the run's); there the first Ctrl+C waits for the call
in flight and keeps its image, a second abandons it.
"""

import argparse
import contextlib
import json
import signal
import sys
import tempfile
import threading
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent / "model3d"))

import artgen_blender  # noqa: E402
import artgen_checks  # noqa: E402
import artgen_ci  # noqa: E402
import artgen_import  # noqa: E402
import artgen_model  # noqa: E402
import artgen_order  # noqa: E402
import artgen_picks  # noqa: E402
import artgen_preset  # noqa: E402
import artgen_providers  # noqa: E402
import artgen_service  # noqa: E402
import artgen_spend  # noqa: E402
import artgen_stock  # noqa: E402
import blend_source  # noqa: E402
import blender_publish  # noqa: E402
import model_scene  # noqa: E402
import model_views  # noqa: E402
from artgen_generators import Cancelled, GenerationError, GeneratorState  # noqa: E402

EXIT_OK = 0
EXIT_FAILED = 1
EXIT_NOT_INSTALLED = 2
EXIT_USAGE = 2  # `check`: a file or a preset that cannot be read
EXIT_CANCELLED = 130
EXIT_SKIPPED = 77  # the convention of the tests: this machine cannot run it
DEFAULT_REFERENCE_MODE = "init"
SOURCE_WORDS = {
    blend_source.STATE_OK: "the .blend is here and unchanged",
    blend_source.STATE_CHANGED: "the .blend has changed since that export",
    blend_source.STATE_MISSING: "the .blend is not in the folder of your .blend files, or cannot be read",
    blend_source.STATE_NO_ROOT: "this machine has no folder of .blend files (source --root <folder>)",
    blend_source.STATE_NO_RECORD: "no record of a source",
    blend_source.STATE_BAD_RECORD: "the record of the source cannot be understood",
}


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
    found = artgen_preset.find_presets(args.app_root)
    if args.json:
        print(json.dumps({
            name: ({"error": str(p), "source": getattr(p, "source", None)} if isinstance(p, Exception) else
                   {"title": p.title, "source": p.source, "provider": p.provider, "workflow": p.workflow.name if p.workflow else None,
                    "size": [p.width, p.height] if p.width else None})
            for name, p in found.items()
        }, indent=2))
    else:
        if not found:
            print(f"no presets in {Path(args.app_root) / 'artgen' / 'presets'}")
        for name, preset in found.items():
            if isinstance(preset, Exception):
                print(f"{name}: BROKEN: {preset}")
            else:
                made_by = f"{preset.provider}, {preset.workflow.name}" if preset.workflow else preset.provider
                print(f"{name}: {preset.title} ({made_by}, {preset.source})")
    return EXIT_FAILED if any(isinstance(p, Exception) for p in found.values()) else EXIT_OK


def load_named_preset(app_root, preset):
    path = Path(preset)
    if path.suffix == ".json":
        return artgen_preset.load_preset(path, app_root)
    return artgen_preset.find_preset(preset, app_root)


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
    way, is awaited; the second raises KeyboardInterrupt."""
    usual = signal.getsignal(signal.SIGINT)

    def ask_to_cancel(signum, frame):
        # Not `usual`: a shell's `&` job starts with SIGINT ignored, which would drop the second Ctrl+C the message offers
        signal.signal(signal.SIGINT, signal.default_int_handler)
        cancel.set()
        print("cancelling after the paid call in flight (Ctrl+C again abandons it, charged at the estimate)", file=sys.stderr, flush=True)

    try:
        yield lambda: signal.signal(signal.SIGINT, ask_to_cancel)
    finally:
        if signal.getsignal(signal.SIGINT) in (ask_to_cancel, signal.default_int_handler):
            signal.signal(signal.SIGINT, usual)


def cmd_generate(args):
    preset = load_named_preset(args.app_root, args.preset)
    out_dir = Path(args.out) if args.out else Path(args.app_root) / "artgen" / "out"
    request = artgen_service.Request(
        preset, args.subject, args.count, args.seed, out_dir, args.name, reference_of_args(args), Path(args.app_root),
        min_pass=args.min_pass, extra=args.extra, max_cost=args.max_cost, engine_program=artgen_model.engine_program(args.engine),
        blender_program=artgen_blender.find_blender(args.blender),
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


def model_refusal(args, verb):
    """What `clean` and `rig` can see is wrong before Blender starts, else None; `verb` is what is done to the file."""
    source, target = Path(args.file), Path(args.out)
    if not source.is_file():
        return f"there is no file at {source}"
    if not is_model(source):
        return f"{source.name} is not a {artgen_model.MODEL_SUFFIX}: only a binary glTF is {verb}"
    if not is_model(target):
        return f"--out must name a {artgen_model.MODEL_SUFFIX} file, not {target.name}"
    if target.resolve() == source.resolve():
        return "--out is the input file: the original is never overwritten"
    return None


def run_in_blender(args, refusal, step, run, lines):
    """The frame of `clean` and `rig`: `refusal` (else no Blender) is exit 2; `run(blender, source, target)` answers like
    artgen_blender.clean_model, the engine judges what was made and `lines(report)` says it."""
    source, target = Path(args.file), Path(args.out)
    blender = artgen_blender.find_blender(args.blender)
    if refusal is None and blender is None:
        refusal = f"no Blender found: pass --blender or set \"{artgen_blender.BLENDER_SETTING}\" in local.json"
    if refusal:
        print(f"error: {refusal}", file=sys.stderr)
        return EXIT_USAGE
    answer = run(blender, source, target)
    engine = artgen_model.engine_program(args.engine)
    verdict = artgen_model.check_model(engine, target) if answer["ok"] and engine else None
    if args.json:
        print(json.dumps({"ok": answer["ok"], "out": str(target), **{k: v for k, v in answer.items() if k != "ok"}, "checks": verdict}, indent=2))
    elif not answer["ok"]:
        print(f"error: the {step} failed: {answer['error']}", file=sys.stderr)
    else:
        for line in lines(answer["report"]):
            print(f"{target}: {line}", flush=True)
        print(check_line(target, verdict) if verdict else f"{target}: not checked (no engine program: pass --engine)", flush=True)
    if not answer["ok"] or (verdict is not None and not verdict["passed"]):
        return EXIT_FAILED
    return EXIT_OK


def cleanup_refusal(args):
    """The sentence of a number of `clean` or `stock --clean` that is out of range, else None."""
    if args.triangles is not None and not 1 <= args.triangles <= artgen_preset.MAX_CLEANUP_TRIANGLES:
        return f"--triangles must be 1 to {artgen_preset.MAX_CLEANUP_TRIANGLES}"
    if args.collision_parts is not None and not 0 <= args.collision_parts <= artgen_preset.MAX_COLLISION_PARTS:
        return f"--collision-parts must be 0 to {artgen_preset.MAX_COLLISION_PARTS}"
    if args.lods is not None and not 1 <= args.lods <= artgen_preset.MAX_LOD_LEVELS:
        return f"--lods must be 1 to {artgen_preset.MAX_LOD_LEVELS}"
    return None


def lods_of_args(args):
    """The `lods` of a preset's `cleanup` that `--lods` stands for, None for the engine's defaults."""
    return None if args.lods is None else {"levels": args.lods}


def lods_refusal(args, engine):
    """The sentence when `--lods` asks for levels and there is no engine program, else None."""
    lods = lods_of_args(args)
    if lods is not None and artgen_model.asks_for_levels(lods) and not engine:
        return f"--lods needs an engine program to make them: none is given or set in \"{artgen_model.ENGINE_SETTING}\" of local.json"
    return None


def cmd_clean(args):
    """A given `.glb` through the cleanup of artgen_blender; the refusals (exit 2) are found before Blender starts."""
    engine = artgen_model.engine_program(args.engine)
    refusal = model_refusal(args, "cleaned") or cleanup_refusal(args) or lods_refusal(args, engine)

    def clean(blender, source, target):
        answer = artgen_blender.clean_model(blender, source, target, triangles=args.triangles, collision_parts=args.collision_parts)
        if answer["ok"]:
            lods = artgen_model.cleanup_lods(engine, target, lods_of_args(args))
            if lods is not None:
                answer["report"] = {**answer["report"], "lods": lods}
        return answer

    return run_in_blender(args, refusal, "cleanup", clean,
                          lambda report: [artgen_blender.summary(report), *artgen_model.lods_lines(report.get("lods"))])


def rig_lines(report):
    lines = [f"joints {report.get('joints')}, clips {', '.join(report.get('clips') or [])}"]
    if report.get("fallbackVertices"):
        lines.append(f"warning: {report['fallbackVertices']} vertices got no automatic weight and follow the nearest bone")
    return lines


def cmd_rig(args):
    """A static humanoid `.glb` through the rigging of artgen_blender, with the refusals of `clean`."""
    return run_in_blender(args, model_refusal(args, "rigged"), "rigging", artgen_blender.rig_model, rig_lines)


def cmd_pipeline(args):
    if args.check:
        if sys.version_info < (3, 11):
            print("skipped: reading pipelines.toml needs Python 3.11")
            return EXIT_SKIPPED
        if args.engine:
            problems = artgen_ci.check_engine(args.check)
        else:
            problems = artgen_ci.check(args.check, args.app_root, args.engine_dir, args.name, args.todo_tag)
        print("\n".join(problems) if problems else "ok")
        return EXIT_FAILED if problems else EXIT_OK
    if args.engine:
        print(artgen_ci.engine_block(), end="")
    else:
        print(artgen_ci.block(args.app_root, args.engine_dir, args.name, args.title, args.todo_tag), end="")
    return EXIT_OK


def cmd_order(args):
    """The order of an app as a text (tools/artgen/ci/order/CLAUDE.md) and, on stderr, how it is filed."""
    import artgen_order_write  # it builds on ci_generate, which builds on this module

    def say(line):
        print(line, file=sys.stderr, flush=True)

    try:
        text = artgen_order_write.write_order(args.app_root, args.preset, args.subject, args.subjects_file, args.app, say)
        data = text.encode("utf-8")
        app = artgen_order.parse_order(text).app
        if args.out:
            Path(args.out).write_bytes(data)
        else:
            sys.stdout.buffer.write(data)
            sys.stdout.flush()
    except (artgen_order.OrderError, OSError) as error:
        say(f"error: {error}")
        return EXIT_USAGE
    todo = Path(__file__).resolve().parents[1] / "todo" / "todo.py"
    body = Path(args.out).resolve() if args.out else "<the text above, as a file>"
    say(f"the order is {len(data)} bytes. File it (the first order of a store adds `--new-tag engine`):\n"
        f"  python3 \"{todo}\" add <id> --area artgen --tag engine --title \"Art order: {app}\" --body-file \"{body}\"\n"
        f"then run the engine's pipeline `artgen` with app = {app} and subject = todo:<id>")
    return EXIT_OK


def describe_accept(pick, name, folder):
    return f"{name} <- {(pick.picture or pick.path).relative_to(folder).as_posix()} ({pick.subject}, {pick.preset})"


def accepted_line(pick, name, answer):
    written = answer.get("png") or answer.get("wav") or answer.get("file")
    if "width" in answer:
        size = f"{answer['width']}x{answer['height']}"
    elif "triangles" in answer:
        size = f"{answer['triangles']} triangles"
    else:
        size = f"{answer.get('seconds', 0):.2f} s"
    return f"accepted {name}: {written}, {size}"


def cmd_accept(args):
    """The picks of a CI run through the editor's Accept; the refusals (exit 2) of the picks are found before the editor starts,
    the editor's own (artgen_import.launch_editor) before any Accept."""
    from bagi_control_client import ControlError
    from bagi_session import SessionError

    app_root = Path(args.app_root)
    folder = Path(args.into) if args.into else app_root / "artgen" / "out" / f"ci-{args.ci_run}"
    command = [args.bagi_ci] if args.bagi_ci else artgen_picks.BAGI_CI_COMMAND
    try:
        if not args.dry_run and not args.exe:
            raise artgen_picks.PicksRefused("--exe (the app's Debug editor) is needed, or --dry-run to only list the picks")
        artgen_picks.fetch(args.ci_run, folder, command)
        picks = artgen_picks.find(folder, args.models)
        taken = artgen_picks.taken_names(app_root)
        if args.name:
            names = artgen_picks.check_names([part.strip() for part in args.name.split(",")], picks, taken, args.replace)
        else:
            names = artgen_picks.derive_names(picks, taken)
        artgen_import.groups_of(picks)  # only for its refusals: picks that cannot be imported start no editor
        for pick, name in zip(picks, names):
            print(describe_accept(pick, name, folder), flush=True)
        if args.dry_run:
            return EXIT_OK
        with artgen_import.launch_editor(args.exe, app_root) as editor:
            artgen_import.import_picks(editor, picks, names, lambda pick, name, answer: print(accepted_line(pick, name, answer), flush=True))
    except artgen_picks.PicksRefused as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_USAGE
    except (artgen_picks.PicksError, ControlError, SessionError) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_FAILED
    print(f"{len(picks)} accepted; review with git status and commit", flush=True)
    return EXIT_OK


def stock_cleaner(args):
    """The Blender a `stock --clean` runs, None without `--clean`; a PicksRefused for flags that need it and a missing Blender."""
    if not args.clean:
        if args.triangles is not None or args.collision_parts is not None or args.lods is not None or args.blender:
            raise artgen_picks.PicksRefused("--triangles, --collision-parts, --lods and --blender belong to --clean")
        return None
    if refusal := cleanup_refusal(args) or lods_refusal(args, artgen_model.engine_program(args.exe)):
        raise artgen_picks.PicksRefused(refusal)
    blender = artgen_blender.find_blender(args.blender)
    if blender is None:
        raise artgen_picks.PicksRefused(f"no Blender found: pass --blender or set \"{artgen_blender.BLENDER_SETTING}\" in local.json")
    return blender


def cmd_stock(args):
    """A model somebody else made through the editor's Accept; the refusals (exit 2) are found before anything is written. With
    `--clean` the file is cleaned into a temporary folder first and the cleaned one is judged, staged and accepted."""
    from bagi_control_client import ControlError
    from bagi_session import SessionError

    app_root = Path(args.app_root)
    source = Path(args.file)
    try:
        if not args.dry_run and not args.exe:
            raise artgen_picks.PicksRefused("--exe (the app's Debug editor) is needed, or --dry-run to only check the file")
        blender = stock_cleaner(args)
        attribution = artgen_stock.attribution_of(args.title, args.author, args.source, args.licence)
        artgen_stock.check_name(app_root, source, args.name, attribution, args.replace)
        engine = artgen_model.engine_program(args.exe)
        # The engine may refuse what the cleanup mends (too many joints), so a file that is cleaned first is judged after it
        verdict = artgen_stock.check(source, None if blender else engine)
        if args.dry_run:
            print(artgen_stock.describe(source, args.name, attribution, verdict, blender=blender), flush=True)
            return EXIT_OK
        notices = app_root / artgen_stock.NOTICES_FILE
        had_notices = notices.is_file()
        with tempfile.TemporaryDirectory(prefix="artgen-stock-") as scratch:
            taken, cleanup = (artgen_stock.clean(source, Path(scratch), blender, engine, args.triangles, args.collision_parts, lods_of_args(args))
                              if blender else (source, None))
            verdict = artgen_stock.check(taken, engine)
            print(artgen_stock.describe(source, args.name, attribution, verdict, cleanup=cleanup), flush=True)
            with artgen_import.launch_editor(args.exe, app_root) as editor:
                pick = artgen_stock.stage(app_root, taken, args.name, attribution, verdict, cleanup)
                artgen_import.import_picks(editor, [pick], [args.name], lambda pick, name, answer: print(accepted_line(pick, name, answer), flush=True))
    except artgen_picks.PicksRefused as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_USAGE
    except (artgen_picks.PicksError, ControlError, SessionError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_FAILED
    if notices.is_file() and not had_notices:
        print(f"{artgen_stock.NOTICES_FILE} is new: run cmake --preset again, so the release build ships its rows", flush=True)
    print("review with git status and commit", flush=True)
    return EXIT_OK


def is_model(path):
    return Path(path).suffix.lower() == artgen_model.MODEL_SUFFIX


def check_line(path, verdict):
    if verdict is None:
        return f"{path}: not applicable (no alpha channel)"
    if verdict["passed"] is None:
        return f"{path}: {'not checked' if is_model(path) else 'cannot be read'}: {verdict['error']}"
    if verdict["passed"]:
        return f"{path}: passed"
    why = f": {verdict['error']}" if "error" in verdict else ""
    return f"{path}: FAILED {', '.join(verdict['failed'])}{why}"


def cmd_check(args):
    """The verdict of each PNG with the thresholds of the named preset (the defaults when it names none, or has the checks off: the
    person asked for them here), and of each .glb by the engine program. A file that gets no verdict counts as a failure, a picture
    without alpha does not."""
    thresholds = None
    if args.preset:
        thresholds = load_named_preset(args.app_root, args.preset).checks
    engine = artgen_model.engine_program(args.engine)
    results = []
    for name in args.files:
        try:
            data = Path(name).read_bytes()
        except OSError as error:
            print(f"error: {error}", file=sys.stderr)
            return EXIT_USAGE
        if not is_model(name):
            results.append((name, artgen_checks.check_png(data, thresholds)))
        elif engine:
            results.append((name, artgen_model.check_model(engine, name)))
        else:
            print(f"error: {name}: the engine checks a model: pass --engine <an app executable> or set "
                  f"\"{artgen_model.ENGINE_SETTING}\" in local.json", file=sys.stderr)
            return EXIT_USAGE
    if args.json:
        print(json.dumps([{"path": name, "checks": verdict} for name, verdict in results], indent=2))
    else:
        for name, verdict in results:
            print(check_line(name, verdict))
    return EXIT_FAILED if any(v is not None and not v["passed"] for _, v in results) else EXIT_OK


def source_models(paths):
    """(model, named by itself) of the files and folders of `source`, in their order. Raises blender_publish.PublishError."""
    models = []
    for path in map(Path, paths):
        if path.is_dir():
            found = (file for file in path.rglob("*") if is_model(file) and not artgen_picks.is_raw(file) and file.is_file())
            models += [(file, False) for file in sorted(found)]
        elif not path.is_file():
            raise blender_publish.PublishError(f"there is no file or folder at {path}")
        elif not is_model(path):
            raise blender_publish.PublishError(f"{path.name} is not a {artgen_model.MODEL_SUFFIX}")
        else:
            models.append((path, True))
    return models


def source_line(model, answer):
    parts = [str(model), answer["source"], SOURCE_WORDS[answer["state"]], answer["file"]]
    line = ": ".join(part for part in parts if part)
    if answer["modelChanged"]:
        line += "; the model was replaced after that export"
    if answer["unsaved"]:
        line += "; exported with unsaved changes"
    return line


def cmd_source(args):
    """Where the .blend of each model is (model3d/blend_source.py). Every path is checked before `--root` is written."""
    try:
        if not args.paths and args.root is None:
            raise blender_publish.PublishError("name a .glb or a folder, or set the folder of your .blend files with --root")
        models = source_models(args.paths)
        root = blend_source.source_root() if args.root is None else blend_source.set_source_root(args.root)
        answers = [(model, named, blend_source.state(model)) for model, named in models]
    except blender_publish.PublishError as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_USAGE
    if args.json:
        print(json.dumps([{"model": str(model), **answer} for model, _, answer in answers], indent=2))
    else:
        if args.root is not None:
            print(f"your .blend files are looked for under {root}")
        if args.paths and not answers:
            print(f"there is no {artgen_model.MODEL_SUFFIX} under {', '.join(args.paths)}")
        for model, _, answer in answers:
            print(source_line(model, answer))
    for _, named, answer in answers:
        unrecorded = answer["state"] == blend_source.STATE_NO_RECORD and not named
        if answer["modelChanged"] or (answer["state"] != blend_source.STATE_OK and not unrecorded):
            return EXIT_FAILED
    return EXIT_OK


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
            p.add_argument("--app-root", required=True, help="the app repository (its artgen/presets/)")
        if name == "generate":
            p.add_argument("--preset", required=True, help="a preset name of the app, or a .json file")
            p.add_argument("--subject", required=True)
            p.add_argument("--count", type=int, default=4)
            p.add_argument("--seed", type=int)
            p.add_argument("--out")
            p.add_argument("--name", default="")
            p.add_argument("--min-pass", type=int, help="how many images must pass their checks (default: the preset's regenerate.minPass, else --count)")
            p.add_argument("--extra", type=int, help="the most extra images made when too few pass (default: the preset's regenerate.extra, else 0)")
            p.add_argument("--max-cost", type=float, help="the most USD this run may spend on a paid provider (only lowers spendLimitPerRun)")
            p.add_argument("--reference-image", help="a picture to start from: under the app root, or an absolute path")
            p.add_argument("--reference-mode", help=f"how the picture is used (default {DEFAULT_REFERENCE_MODE})")
            p.add_argument("--reference-weight", type=float, help="how strongly the picture holds, above 0 and below 1 (higher keeps more)")
            p.add_argument("--engine", help="the app executable that judges a model (default: engineProgram of local.json)")
            p.add_argument("--blender", help="the Blender program that cleans a model (default: blenderProgram of local.json, PATH)")
    clean = sub.add_parser("clean", help="make a .glb the engine takes: decimate it and keep its skin within the limits, in headless Blender")
    clean.add_argument("file", help="the .glb to clean")
    clean.add_argument("--out", required=True, help="where the cleaned .glb is written")
    clean.add_argument("--triangles", type=int, help="the triangle budget (default: triangleBudget of model3d/export_settings.json)")
    clean.add_argument("--collision-parts", type=int, help="the most collision parts, 0 for none (default: collision.parts of the settings file)")
    clean.add_argument("--lods", type=int, metavar="N", help="levels of detail, level 0 included, 1 for none (default: the engine's)")
    clean.add_argument("--blender", help="the Blender program (default: blenderProgram of local.json, PATH, the standard places)")
    clean.add_argument("--engine", help="the app executable that judges the result (default: engineProgram of local.json)")
    clean.add_argument("--json", action="store_true")
    rig = sub.add_parser("rig", help="give a static humanoid .glb a skeleton and the clips idle and walk, in headless Blender")
    rig.add_argument("file", help="the .glb to rig: a humanoid in a T or A pose, its front +Z")
    rig.add_argument("--out", required=True, help="where the rigged .glb is written")
    rig.add_argument("--blender", help="the Blender program (default: blenderProgram of local.json, PATH, the standard places)")
    rig.add_argument("--engine", help="the app executable that judges the result (default: engineProgram of local.json)")
    rig.add_argument("--json", action="store_true")
    views = sub.add_parser("views", help="a picture of four views of every .glb of a file or a folder, made in headless Blender")
    model_views.add_arguments(views)
    scene = sub.add_parser("scene", help="one .blend with every .glb of a folder on a grid, made in headless Blender")
    model_scene.add_arguments(scene)
    check = sub.add_parser("check", help="run the checks of a cut-out on PNG files, or the engine's on .glb files")
    check.add_argument("files", nargs="+", metavar="file")
    check.add_argument("--engine", help="the app executable that judges a .glb (default: engineProgram of local.json)")
    check.add_argument("--preset", help="a preset name or .json file whose thresholds are used (default: the defaults)")
    check.add_argument("--app-root", help="the app repository, to find the preset")
    check.add_argument("--json", action="store_true")
    pipeline = sub.add_parser("pipeline", help="print or check the artgen block of an app's pipelines.toml")
    whose = pipeline.add_mutually_exclusive_group(required=True)
    whose.add_argument("--app-root", help="the app repository (its artgen/presets/)")
    whose.add_argument("--engine", action="store_true", help="the engine's own pipeline; the options of an app's block are not read")
    pipeline.add_argument("--engine-dir", default="engine", help="where the app's CI steps find the engine (default engine)")
    pipeline.add_argument("--name", default="artgen", help="the pipeline's name in pipelines.toml (default artgen)")
    pipeline.add_argument("--title", help="the app's name in the pipeline's title (default: the app folder's name)")
    pipeline.add_argument("--todo-tag", metavar="TAG", help="the subject may be an open todo entry of the area artgen with this tag (printed form; with --check, demanded)")
    pipeline.add_argument("--check", metavar="FILE", help="check this pipelines.toml against the presets instead of printing the block")
    order = sub.add_parser("order", help="write the order by which an app has the engine's pipeline make its art")
    order.add_argument("--app-root", required=True, help="the app repository (its artgen/)")
    order.add_argument("--preset", required=True, help="a preset name of the app or the engine")
    what = order.add_mutually_exclusive_group(required=True)
    what.add_argument("--subject", help="what to make")
    what.add_argument("--subjects-file", metavar="FILE", help="a subject file with a `subjects:` list of objects")
    order.add_argument("--app", help="the app's name as the page's `app` takes it (default: the app folder's name)")
    order.add_argument("--out", metavar="FILE", help="where the text is written (default: stdout)")
    accept = sub.add_parser("accept", help="take the picks of a CI run into the app through the editor's Accept")
    accept.add_argument("--ci-run", type=int, required=True, metavar="N", help="the run of the CI server (bagi-ci picks N)")
    accept.add_argument("--app-root", required=True, help="the app repository")
    accept.add_argument("--exe", help="the app's Debug editor (a build with the editor); not needed with --dry-run")
    accept.add_argument("--into", help="where the picks are downloaded (default <app root>/artgen/out/ci-N)")
    accept.add_argument("--models", metavar="FOLDER", help="where the models of marked pictures are, by file name (default: this machine's model store)")
    accept.add_argument("--name", help="one name per pick, in the order of the list, comma-separated (default: derived from the subjects)")
    accept.add_argument("--replace", action="store_true", help="let a --name replace a sprite or a file the app already has")
    accept.add_argument("--dry-run", action="store_true", help="download and list the picks with their names, change nothing in the app")
    accept.add_argument("--bagi-ci", metavar="PROGRAM", help="the CI client (default bagi-ci on PATH)")
    stock = sub.add_parser("stock", help="take a model somebody else made into the app, with its attribution")
    stock.add_argument("file", help="the .glb to take")
    stock.add_argument("--app-root", required=True, help="the app repository")
    stock.add_argument("--name", required=True, help="the name of the model in the app (assets/artgen/<name>.glb)")
    stock.add_argument("--title", required=True, help="what its author calls it")
    stock.add_argument("--author", required=True, help="who made it")
    stock.add_argument("--source", required=True, metavar="URL", help="where it was taken from")
    stock.add_argument("--licence", required=True, help=f"one of {', '.join(artgen_stock.LICENCES)}")
    stock.add_argument("--exe", help="the app's Debug editor (a build with the editor); not needed with --dry-run")
    stock.add_argument("--replace", action="store_true", help="let --name replace a file the app already has")
    stock.add_argument("--dry-run", action="store_true", help="check and list, change nothing in the app")
    stock.add_argument("--clean", action="store_true", help="clean the file in Blender first (heavy or over-jointed models); the original is kept")
    stock.add_argument("--triangles", type=int, metavar="N", help="with --clean: the triangle budget (default: the settings file's)")
    stock.add_argument("--collision-parts", type=int, metavar="N", help="with --clean: the most collision parts, 0 for none (default: the settings file's)")
    stock.add_argument("--lods", type=int, metavar="N", help="with --clean: levels of detail, level 0 included, 1 for none (default: the engine's)")
    stock.add_argument("--blender", metavar="PROGRAM", help="with --clean: the Blender program (default: blenderProgram of local.json, PATH, the standard places)")
    source = sub.add_parser("source", help="say where the .blend of a model is and whether this machine has it unchanged")
    source.add_argument("paths", nargs="*", metavar="file.glb|folder")
    source.add_argument("--root", metavar="FOLDER", help="the folder of your .blend files on this machine (kept in local.json)")
    source.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)
    try:
        commands = {"status": cmd_status, "presets": cmd_presets, "generate": cmd_generate, "check": cmd_check, "clean": cmd_clean, "rig": cmd_rig,
                    "pipeline": cmd_pipeline, "order": cmd_order,
                    "accept": cmd_accept, "stock": cmd_stock, "views": model_views.run_command, "scene": model_scene.run_command,
                    "source": cmd_source}
        return commands[args.command](args)
    except (artgen_preset.PresetError, artgen_service.RequestError, GenerationError, artgen_ci.PipelineError) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_USAGE if args.command == "check" else EXIT_FAILED


if __name__ == "__main__":
    sys.exit(main())
