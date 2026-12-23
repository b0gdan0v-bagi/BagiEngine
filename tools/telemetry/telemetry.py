#!/usr/bin/env python3
"""Reads what the Telemetry of apps sent to their receiver (`tools/telemetry/CLAUDE.md`). Standard library only, Python 3.10+.

    python3 <engine>/tools/telemetry/telemetry.py download|report|pull [--url U] [--mirror DIR]
    python3 <engine>/tools/telemetry/telemetry.py file-crashes --area A [--dry-run] [--limit N]
    python3 <engine>/tools/telemetry/telemetry.py keep-symbols BINARY --target NAME

Exit 0: done. 1: the receiver could not be read whole, a binary gave no symbols to keep or the todo store refused. 2: a setting is missing or unusable.
"""

import argparse
import os
import sys
from collections.abc import Mapping, Sequence
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "web"))

import site_upload  # noqa: E402
import telemetry_crashes  # noqa: E402
import telemetry_receiver  # noqa: E402
import telemetry_report  # noqa: E402
import telemetry_symbols  # noqa: E402
from telemetry_receiver import Mirror, ReceiverError, SettingsError  # noqa: E402
from telemetry_symbols import SymbolsError  # noqa: E402

URL_VARIABLE = "BAGI_TELEMETRY_READ_URL"
TOKEN_VARIABLE = "BAGI_TELEMETRY_COLLECT_TOKEN"

EXIT_OK = 0
EXIT_FAILED = 1
EXIT_SETTINGS = 2
DEFAULT_FILING_LIMIT = 5


def setting(name: str, environ: Mapping[str, str], cwd: Path) -> str | None:
    """The environment first, else `.env` of the current folder."""
    if environ.get(name):
        return environ[name]
    env_file = cwd / site_upload.ENV_FILE
    if not env_file.is_file():
        return None
    try:
        return site_upload.env_value(env_file, name) or None
    except site_upload.UploadError as error:
        raise SettingsError(str(error)) from None


def _address(arguments: argparse.Namespace, environ: Mapping[str, str], cwd: Path) -> telemetry_receiver.Address | None:
    url = arguments.url or setting(URL_VARIABLE, environ, cwd)
    return telemetry_receiver.parse_address(url) if url else None


def _mirror_folder(arguments: argparse.Namespace, address: telemetry_receiver.Address | None) -> Path:
    if arguments.mirror:
        return Path(arguments.mirror).expanduser()
    if address is None:
        raise SettingsError(f"neither --url, {URL_VARIABLE} nor --mirror says which mirror")
    return Path.home() / ".bagi" / "telemetry" / "mirror" / address.mirror_name


def _download(arguments: argparse.Namespace, environ: Mapping[str, str], cwd: Path) -> int:
    address = _address(arguments, environ, cwd)
    if address is None:
        raise SettingsError(f"no receiver: give --url or set {URL_VARIABLE} (environment or .env)")
    token = setting(TOKEN_VARIABLE, environ, cwd)
    if not token:
        raise SettingsError(f"no {TOKEN_VARIABLE} in the environment or .env")
    if not site_upload.TOKEN_PATTERN.fullmatch(token):
        raise SettingsError(f"{TOKEN_VARIABLE} must be printable ASCII with no space")
    mirror = Mirror.open(_mirror_folder(arguments, address), address, create=True)
    result = telemetry_receiver.download(telemetry_receiver.Receiver(address, token), mirror)
    for failure in result.failures:
        print(f"telemetry: {failure}", file=sys.stderr)
    print(f"{result.fetched} pieces downloaded, {result.present} already here, {result.removed} removed, "
          f"{result.gone} gone before they were read\nmirror: {mirror.folder}")
    return EXIT_FAILED if result.failures else EXIT_OK


def _read_mirror(arguments: argparse.Namespace, environ: Mapping[str, str], cwd: Path) -> Mirror:
    # A named mirror needs no address, and the one of the environment may be another receiver's
    address = None if arguments.mirror and not arguments.url else _address(arguments, environ, cwd)
    return Mirror.open(_mirror_folder(arguments, address), address, create=False)


def _symbols(arguments: argparse.Namespace, environ: Mapping[str, str], tools: telemetry_crashes.Tools) -> telemetry_crashes.Symbols:
    return telemetry_crashes.Symbols(telemetry_symbols.store_folder(environ), tools, arguments.symbols_app or "")


def _report(arguments: argparse.Namespace, environ: Mapping[str, str], cwd: Path) -> int:
    mirror = _read_mirror(arguments, environ, cwd)
    tools = telemetry_crashes.find_tools(environ)
    symbols = _symbols(arguments, environ, tools)

    def crash_section(contents: telemetry_report.Contents) -> list[str]:
        return telemetry_crashes.report_lines(telemetry_crashes.group_crashes(contents, symbols), tools)

    print(f"report: {telemetry_report.write_report(mirror, crash_section)}")
    return EXIT_OK


def _file_crashes(arguments: argparse.Namespace, environ: Mapping[str, str], cwd: Path) -> int:
    mirror = _read_mirror(arguments, environ, cwd)
    tools = telemetry_crashes.find_tools(environ)
    groups = telemetry_crashes.group_crashes(telemetry_report.read_mirror(mirror), _symbols(arguments, environ, tools))
    telemetry_crashes.file_groups(groups, tools, arguments.area, arguments.todo_cli, cwd, arguments.limit, arguments.dry_run)
    return EXIT_OK


def _pull(arguments: argparse.Namespace, environ: Mapping[str, str], cwd: Path) -> int:
    # A download that failed, in part or whole, does not hide the report of what the mirror holds
    try:
        downloaded = _download(arguments, environ, cwd)
    except ReceiverError as error:
        print(f"telemetry: {error}", file=sys.stderr)
        downloaded = EXIT_FAILED
    reported = _report(arguments, environ, cwd)
    return downloaded or reported


def _keep_symbols(arguments: argparse.Namespace, environ: Mapping[str, str], cwd: Path) -> int:
    store = telemetry_symbols.store_folder(environ)
    for entry in telemetry_symbols.keep_binary(cwd / arguments.binary, arguments.target, store):
        print(f"symbols: {entry}")
    return EXIT_OK


def main(argv: Sequence[str] | None = None, environ: Mapping[str, str] = os.environ, cwd: Path | None = None,
         todo_cli: Sequence[str] | None = None) -> int:
    """`todo_cli` is the command `file-crashes` files through (default: the store's CLI beside this tool)."""
    parser = argparse.ArgumentParser(prog="telemetry.py", description="Reads what the Telemetry of apps sent.", allow_abbrev=False)
    commands = parser.add_subparsers(dest="command", required=True)
    for name, run, help_text in (("download", _download, "mirror what the receiver holds"),
                                 ("report", _report, "write <mirror>/report/ from the mirror"),
                                 ("pull", _pull, "download, then report"),
                                 ("file-crashes", _file_crashes, "file a todo entry for each new crash group of the mirror")):
        command = commands.add_parser(name, help=help_text, allow_abbrev=False)
        command.add_argument("--url", help=f"the receiver's address (else {URL_VARIABLE})")
        command.add_argument("--mirror", help="the mirror folder, outside any repository (default under ~/.bagi/telemetry/mirror)")
        if run is not _download:
            command.add_argument("--symbols-app", help="the target whose symbol map to take when several pages match a crash")
        if run is _file_crashes:
            command.add_argument("--area", required=True, help="the area of the todo store the entries go to")
            command.add_argument("--dry-run", action="store_true", help="say what would be filed")
            command.add_argument("--limit", type=int, default=DEFAULT_FILING_LIMIT, help="entries filed in one run")
        command.set_defaults(run=run)
    keep = commands.add_parser("keep-symbols", help="keep what a binary's crash stacks are read by", allow_abbrev=False)
    keep.add_argument("binary", help="the executable that was built")
    keep.add_argument("--target", required=True, help="the app's executable target")
    keep.set_defaults(run=_keep_symbols)
    arguments = parser.parse_args(argv)
    arguments.todo_cli = todo_cli or telemetry_crashes.default_todo_cli()
    try:
        return arguments.run(arguments, environ, cwd or Path.cwd())
    except SettingsError as error:
        print(f"telemetry: {error}", file=sys.stderr)
        return EXIT_SETTINGS
    except (ReceiverError, SymbolsError, telemetry_crashes.FilingError) as error:
        print(f"telemetry: {error}", file=sys.stderr)
        return EXIT_FAILED
    except OSError as error:
        print(f"telemetry: {type(error).__name__}: {error.strerror} ({error.filename})", file=sys.stderr)
        return EXIT_FAILED


if __name__ == "__main__":
    sys.exit(main())
