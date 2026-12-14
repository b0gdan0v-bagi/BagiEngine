"""What the importers of this folder share: the command line, how a run reports and writes, and how finely a curve is baked.

A run prints its warnings, then either one `error:` line and writes nothing, or the sprite names the file draws. Exit 0, 1 (a refusal, or a
`--check` difference), 2 (a bad command line, a file that cannot be read or written). Standard library only, Python 3.10+.
"""

import argparse
import os
import sys
from collections.abc import Callable
from pathlib import Path

from json_reads import Warnings
from skeleton_xml import Skeleton, SkeletonError, render

SUFFIX = ".skeleton.xml"

EXIT_OK = 0
EXIT_REFUSED = 1
EXIT_USAGE = 2

# A stretch of a curve that one engine curve cannot hold becomes this many linear keys a second, and no fewer than the minimum
BAKE_KEYS_PER_SECOND = 30
MIN_BAKE_KEYS = 4
STEP_LEAD = 0.001  # seconds a baked stretch holds its values before a jump, so that the jump stays one


def argument_parser(description: str, source: str, source_help: str) -> argparse.ArgumentParser:
    """The arguments every importer takes; `source` names the positional one. An importer adds its own to the result."""
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument(source, type=Path, help=source_help)
    parser.add_argument("-o", "--output", type=Path, required=True, metavar=f"NAME{SUFFIX}", help="the file to write; NAME is the skeleton's name")
    parser.add_argument("--sprite-prefix", default="", metavar="TEXT", help="put before every sprite name")
    parser.add_argument("--check", action="store_true", help="write nothing; exit 1 when the file differs from the conversion")
    return parser


def parse_arguments(parser: argparse.ArgumentParser, argv: list[str] | None) -> argparse.Namespace:
    arguments = parser.parse_args(argv)
    if not arguments.output.name.endswith(SUFFIX) or arguments.output.name == SUFFIX:
        parser.error(f"the output is named NAME{SUFFIX}")
    return arguments


def sprite_names(skeleton: Skeleton) -> list[str]:
    """Every sprite the skeleton draws, once, in the order of the file."""
    return list(dict.fromkeys(entry.attachment.sprite for skin in skeleton.skins for entry in skin.entries))


def run(source: Path, arguments: argparse.Namespace, convert: Callable[[bytes, str, Warnings], Skeleton]) -> int:
    """Converts `source` by `convert` (its bytes, the skeleton's name, where to warn) and writes or checks the output; the exit code."""
    try:
        content = source.read_bytes()
    except OSError as error:
        print(f"error: {source}: cannot read: {error.strerror}", file=sys.stderr)
        return EXIT_USAGE

    warnings = Warnings()
    failure = None
    try:
        skeleton = convert(content, arguments.output.name.removesuffix(SUFFIX), warnings)
        data = render(skeleton)
    except SkeletonError as error:
        failure = error
    for line in warnings.lines():
        print(line, file=sys.stderr)
    if failure is not None:
        print(f"error: {failure.where}: {failure.what}", file=sys.stderr)
        return EXIT_REFUSED

    try:
        if arguments.check:
            if not arguments.output.is_file() or arguments.output.read_bytes() != data:
                print(f"error: {arguments.output}: differs from the conversion of {source}", file=sys.stderr)
                return EXIT_REFUSED
        else:
            temporary = arguments.output.with_name(arguments.output.name + ".tmp")
            temporary.write_bytes(data)
            os.replace(temporary, arguments.output)
    except OSError as error:
        print(f"error: {arguments.output}: {error.strerror}", file=sys.stderr)
        return EXIT_USAGE
    for sprite in sprite_names(skeleton):
        print(sprite)
    return EXIT_OK


def exit_with(main: Callable[[], int]) -> None:
    """The end of an importer started as a script."""
    for stream in (sys.stdout, sys.stderr):  # a name from the source file must print on any console
        stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    sys.exit(main())
