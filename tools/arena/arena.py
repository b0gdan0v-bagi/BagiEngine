"""The command line of the arena runner (`tools/arena/CLAUDE.md`). Standard library only.

    python3 <engine>/tools/arena/arena.py [--root DIR] check <task>
    python3 <engine>/tools/arena/arena.py [--root DIR] schema [--check]

Exit code: 0 done, 2 refused (wrong arguments, an invalid task, a refused command; nothing was changed), 1 an error
(also `schema --check` of a stale schema file).
"""

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import arena_host  # noqa: E402
import arena_project  # noqa: E402
import arena_schema  # noqa: E402
import arena_tasks  # noqa: E402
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


def command_check(catalog: arena_tasks.Catalog, options) -> int:
    found = arena_tasks.problems(catalog, options.task)
    for line in found or ["ok"]:
        say(line)
    return EXIT_REFUSED if found else EXIT_DONE


def command_schema(catalog: arena_tasks.Catalog, options) -> int:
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


def parser() -> argparse.ArgumentParser:
    top = argparse.ArgumentParser(prog="arena", description="The runner of a game's bot arena.")
    top.add_argument("--root", default=".", help="the checkout of the game (default: the current folder)")
    commands = top.add_subparsers(dest="command", required=True)
    check = commands.add_parser("check", help="say whether a task can start, with every reason when it cannot")
    check.add_argument("task")
    check.set_defaults(run=command_check)
    schema = commands.add_parser("schema", help="write the schema file of the task files")
    schema.add_argument("--check", action="store_true", help="only say whether the file is up to date")
    schema.set_defaults(run=command_schema)
    return top


def main(argv: list[str] | None = None) -> int:
    options = parser().parse_args(argv)
    try:
        catalog = arena_tasks.open_catalog(arena_project.load_project(Path(options.root)))
        return options.run(catalog, options)
    except Refused as error:
        say(f"arena: {error}", sys.stderr)
        return EXIT_REFUSED
    except (ArenaError, OSError) as error:
        say(f"arena: {error}", sys.stderr)
        return EXIT_ERROR


if __name__ == "__main__":
    sys.exit(main())
