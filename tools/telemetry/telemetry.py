#!/usr/bin/env python3
"""Reads what the Telemetry of apps sent to their receiver (`tools/telemetry/CLAUDE.md`). Standard library only, Python 3.10+.

    python3 <engine>/tools/telemetry/telemetry.py download|report|pull [--url U] [--mirror DIR]
    python3 <engine>/tools/telemetry/telemetry.py keep-symbols BINARY --target NAME

Exit 0: done. 1: the receiver could not be read whole, or a binary gave no symbols to keep. 2: a setting is missing or unusable.
"""

import argparse
import os
import sys
from collections.abc import Mapping, Sequence
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "web"))

import site_upload  # noqa: E402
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


def _report(arguments: argparse.Namespace, environ: Mapping[str, str], cwd: Path) -> int:
    # A named mirror needs no address, and the one of the environment may be another receiver's
    address = None if arguments.mirror and not arguments.url else _address(arguments, environ, cwd)
    mirror = Mirror.open(_mirror_folder(arguments, address), address, create=False)
    print(f"report: {telemetry_report.write_report(mirror)}")
    return EXIT_OK


def _pull(arguments: argparse.Namespace, environ: Mapping[str, str], cwd: Path) -> int:
    # A piece that could not be taken does not hide the report of the others
    downloaded = _download(arguments, environ, cwd)
    reported = _report(arguments, environ, cwd)
    return downloaded or reported


def _keep_symbols(arguments: argparse.Namespace, environ: Mapping[str, str], cwd: Path) -> int:
    store = telemetry_symbols.store_folder(environ)
    for entry in telemetry_symbols.keep_binary(cwd / arguments.binary, arguments.target, store):
        print(f"symbols: {entry}")
    return EXIT_OK


def main(argv: Sequence[str] | None = None, environ: Mapping[str, str] = os.environ, cwd: Path | None = None) -> int:
    parser = argparse.ArgumentParser(prog="telemetry.py", description="Reads what the Telemetry of apps sent.", allow_abbrev=False)
    commands = parser.add_subparsers(dest="command", required=True)
    for name, run, help_text in (("download", _download, "mirror what the receiver holds"),
                                 ("report", _report, "write <mirror>/report/ from the mirror"),
                                 ("pull", _pull, "download, then report")):
        command = commands.add_parser(name, help=help_text, allow_abbrev=False)
        command.add_argument("--url", help=f"the receiver's address (else {URL_VARIABLE})")
        command.add_argument("--mirror", help="the mirror folder, outside any repository (default under ~/.bagi/telemetry/mirror)")
        command.set_defaults(run=run)
    keep = commands.add_parser("keep-symbols", help="keep what a binary's crash stacks are read by", allow_abbrev=False)
    keep.add_argument("binary", help="the executable that was built")
    keep.add_argument("--target", required=True, help="the app's executable target")
    keep.set_defaults(run=_keep_symbols)
    arguments = parser.parse_args(argv)
    try:
        return arguments.run(arguments, environ, cwd or Path.cwd())
    except SettingsError as error:
        print(f"telemetry: {error}", file=sys.stderr)
        return EXIT_SETTINGS
    except (ReceiverError, SymbolsError) as error:
        print(f"telemetry: {error}", file=sys.stderr)
        return EXIT_FAILED
    except OSError as error:
        print(f"telemetry: {type(error).__name__}: {error.strerror} ({error.filename})", file=sys.stderr)
        return EXIT_FAILED


if __name__ == "__main__":
    sys.exit(main())
