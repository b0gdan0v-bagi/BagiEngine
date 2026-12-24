"""The command line of the arena runner (`tools/arena/CLAUDE.md`). Standard library only.

    python3 <engine>/tools/arena/arena.py [--root DIR] check (<task> | --task-file PATH [--name ID])
    python3 <engine>/tools/arena/arena.py [--root DIR] schema [--check]
    python3 <engine>/tools/arena/arena.py [--root DIR] start (<task> | --task-file PATH [--name ID]) [--scale S]
    python3 <engine>/tools/arena/arena.py [--root DIR] pause|resume|stop <run>
    python3 <engine>/tools/arena/arena.py [--root DIR] threads <run> <n>
    python3 <engine>/tools/arena/arena.py [--root DIR] list [--json]
    python3 <engine>/tools/arena/arena.py [--root DIR] report <run>
    python3 <engine>/tools/arena/arena.py [--root DIR] pack <run>
    python3 <engine>/tools/arena/arena.py [--root DIR] export <run>
    python3 <engine>/tools/arena/arena.py [--root DIR] rerun <run> <case>

Exit code: 0 done, 2 refused (wrong arguments, an invalid task, a refused command; nothing was changed), 1 an error
(also `schema --check` of a stale schema file).
"""

import argparse
import functools
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import arena_export  # noqa: E402
import arena_host  # noqa: E402
import arena_list  # noqa: E402
import arena_pack  # noqa: E402
import arena_project  # noqa: E402
import arena_run  # noqa: E402
import arena_schema  # noqa: E402
import arena_tasks  # noqa: E402
import arena_worker  # noqa: E402
from arena_api import ArenaError, Refused  # noqa: E402

EXIT_DONE = 0
EXIT_ERROR = 1
EXIT_REFUSED = 2


def say(text: str, stream=None) -> None:
    """A line as UTF-8 bytes: what a task says must not depend on the console's code page."""
    stream = stream or sys.stdout
    stream.flush()
    stream.buffer.write((text + "\n").encode("utf-8", errors="replace"))
    stream.buffer.flush()


def project_of(options) -> arena_project.Project:
    return arena_project.load_project(Path(options.root))


def catalog_of(options) -> arena_tasks.Catalog:
    return arena_tasks.open_catalog(project_of(options))


def chosen_task(options, catalog: arena_tasks.Catalog) -> str | arena_tasks.Task | arena_tasks.InvalidTask:
    """The task of a folder by its name, or the task file of `--task-file` read once."""
    if options.task_file is None:
        return options.task
    return arena_tasks.read_task_file(catalog, Path(options.task_file), options.name)


def command_check(options) -> int:
    catalog = catalog_of(options)
    task = chosen_task(options, catalog)
    found = arena_tasks.problems(catalog, task) if isinstance(task, str) else arena_tasks.problems(catalog, task.name, task)
    for line in found or ["ok"]:
        say(line)
    return EXIT_REFUSED if found else EXIT_DONE


def command_schema(options) -> int:
    catalog = catalog_of(options)
    path = catalog.project.schema
    text = arena_schema.schema_text(catalog.schemas)
    if not options.check:
        arena_host.write_atomic(path, text)
        say(f"wrote {path}")
        return EXIT_DONE
    # A checkout may have turned the line ends into the OS's own, which makes no schema stale.
    if not path.is_file() or path.read_bytes().replace(b"\r\n", b"\n") != text.encode("utf-8"):
        say(f"stale: {path} is not what the command 'schema' writes")
        return EXIT_ERROR
    say("ok")
    return EXIT_DONE


def command_start(options) -> int:
    catalog = catalog_of(options)
    task = chosen_task(options, catalog)
    if isinstance(task, arena_tasks.InvalidTask):
        raise task
    say(arena_worker.start(catalog, task, options.scale))
    return EXIT_DONE


def command_control(options) -> int:
    """A command to a run: it needs the rules block only, so a broken adapter in the checkout cannot keep a run going."""
    options.act(project_of(options), options.id, *([options.threads] if "threads" in options else []))
    say("ok")
    return EXIT_DONE


def command_list(options) -> int:
    answer = arena_list.collect(project_of(options))
    for line in [arena_list.encoded(answer)] if options.json else arena_list.text_lines(answer):
        say(line)
    return EXIT_DONE


def command_report(options) -> int:
    folder = arena_worker.run_folder(project_of(options), options.id)
    try:
        report = arena_host.read_head(folder / arena_run.REPORT_FILE)
    except FileNotFoundError as error:
        raise Refused(f"report: the run '{options.id}' has no report yet") from error
    sys.stdout.buffer.write(report)  # as the run wrote it, whatever the console's code page is
    sys.stdout.buffer.flush()
    return EXIT_DONE


def command_pack(options) -> int:
    say(str(arena_pack.pack(arena_worker.run_folder(project_of(options), options.id))))
    return EXIT_DONE


def command_export(options) -> int:
    say(str(arena_export.export(arena_worker.run_folder(project_of(options), options.id))))
    return EXIT_DONE


def command_rerun(options) -> int:
    folder = arena_worker.run_folder(project_of(options), options.id)
    # The stream is bound now: inside, what is printed to stdout goes to stderr, for the adapter's sake.
    arena_export.rerun(folder, options.case, functools.partial(say, stream=sys.stdout))
    return EXIT_DONE


def command_worker(options) -> int:
    return arena_worker.work(Path(options.folder))


def add_task_source(command: argparse.ArgumentParser) -> None:
    command.add_argument("task", nargs="?", help="a task of the tasks folder")
    command.add_argument("--task-file", metavar="PATH", help="a task file anywhere on disk, instead of a task of the folder")
    command.add_argument("--name", metavar="ID", help="the name of the task of --task-file (default: the file's stem), the id of its todo entry")


def parser() -> argparse.ArgumentParser:
    top = argparse.ArgumentParser(prog="arena", description="The runner of a game's bot arena.")
    top.add_argument("--root", default=".", help="the checkout of the game (default: the current folder)")
    commands = top.add_subparsers(dest="command", required=True, metavar="<command>")
    check = commands.add_parser("check", help="say whether a task can start, with every reason when it cannot")
    add_task_source(check)
    check.set_defaults(run=command_check)
    schema = commands.add_parser("schema", help="write the schema file of the task files")
    schema.add_argument("--check", action="store_true", help="only say whether the file is up to date")
    schema.set_defaults(run=command_schema)
    start = commands.add_parser("start", help="start a run of a task in the background, or queue it; prints the run's id")
    add_task_source(start)
    start.add_argument("--scale", type=float, default=1.0, help="below 1: a rehearsal on fewer seeds, far from the real ones, or on fewer cases")
    start.set_defaults(run=command_start)
    for name, act, text in (("pause", arena_worker.pause, "pause a run after the portion in flight"),
                            ("resume", arena_worker.resume, "go on with a paused, stopped or failed run"),
                            ("stop", arena_worker.stop, "stop a run at once"),
                            ("threads", arena_worker.set_threads, "say how many threads a run may take, from its next portion on")):
        control = commands.add_parser(name, help=text)
        control.add_argument("id", metavar="run")
        if name == "threads":
            control.add_argument("threads", type=int)
        control.set_defaults(run=command_control, act=act)
    listed = commands.add_parser("list", help="the tasks of the game and its runs")
    listed.add_argument("--json", action="store_true", help="as one JSON object of contract 1, for another program")
    listed.set_defaults(run=command_list)
    report = commands.add_parser("report", help="print the report of a run")
    report.add_argument("id", metavar="run")
    report.set_defaults(run=command_report)
    packed = commands.add_parser("pack", help="write the small result pack of a run, to take elsewhere; prints its folder")
    packed.add_argument("id", metavar="run")
    packed.set_defaults(run=command_pack)
    exported = commands.add_parser("export", help="write the cases a run has played as a CSV file; prints its path")
    exported.add_argument("id", metavar="run")
    exported.set_defaults(run=command_export)
    again = commands.add_parser("rerun", help="play one case of a run again, alone, and compare its values with the run's")
    again.add_argument("id", metavar="run")
    again.add_argument("case")
    again.set_defaults(run=command_rerun)
    worker = commands.add_parser("_worker")  # what `start` and `resume` run from a run's own copy of the runner
    worker.add_argument("folder")
    worker.set_defaults(run=command_worker)
    return top


def main(argv: list[str] | None = None) -> int:
    top = parser()
    options = top.parse_args(argv)
    if options.command in ("check", "start") and (options.task is None) == (options.task_file is None):
        top.error("give a task of the tasks folder or --task-file, not both and not neither")
    if options.command in ("check", "start") and options.name is not None and options.task_file is None:
        top.error("--name goes with --task-file")
    try:
        return options.run(options)
    except Refused as error:
        say(f"arena: {error}", sys.stderr)
        return EXIT_REFUSED
    except (ArenaError, OSError) as error:
        say(f"arena: {error}", sys.stderr)
        return EXIT_ERROR


if __name__ == "__main__":
    sys.exit(main())
