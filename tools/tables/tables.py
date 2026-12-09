#!/usr/bin/env python3
"""Turns the CSV sheets of a game's balance tables into generated, checked XML configs of reflected types, and checks that nobody edited them.

    tables.py fetch  --manifest tables.json --csv-dir sheets [--spreadsheet ID] [--base-url URL] [--timeout SECONDS]
    tables.py import --manifest tables.json --csv-dir sheets --out-dir config  (--schema schema.json | --exe BUILT_GAME | --preset P --game G [--root R])
    tables.py check  --manifest tables.json --out-dir config

`fetch` downloads every sheet of the manifest from the Google spreadsheet it names (shared as "Anyone with the link: Viewer") into the CSV folder, all or
none, so the folder is the offline copy `import` reads; `import` never touches the network. `import` checks every cell against the schema of the
game, a JSON file or the built game asked for it (`tools/schema/export_schema.py`, `--startup-timeout SECONDS`; this tool never knows a game type),
lists every error as `<sheet>!<cell> (<column>): <message>` (up to MAX_ERRORS) and writes nothing when there is one. `check` reads the generated
header of each config of the manifest, prints `ok <path>` for a good one and reports a missing file, a missing header or a body that no longer
matches its hash. Exit code: 0 ok, 1 errors in the data, a hand-edited config or a sheet that could not be
fetched, 2 a bad command line, manifest, schema (also a game that cannot give it) or sheet file. Standard library only.
"""

import argparse
import sys
from collections.abc import Callable
from pathlib import Path
from urllib.parse import urlsplit

from csv_table import SheetError, read_sheet
from fetch import FetchError, fetch_sheet, sheet_url
from manifest import ManifestError, load_manifest, read_manifest, walk_specs
from schema_model import Schema, SchemaError
from schema_source import DEFAULT_STARTUP_TIMEOUT, load_schema_file, schema_from_game, schema_from_preset
from table_import import DataError, TableRows, link_rows, read_table
from table_tree import ConfigTree, resolve_tables
from tables_common import (
    CONFIG_EXTENSION,
    CSV_EXTENSION,
    DEFAULT_FETCH_TIMEOUT,
    EXIT_BAD_USAGE,
    EXIT_FAILED,
    EXIT_PASSED,
    MAX_ERRORS,
    SHEETS_BASE_URL,
    SPREADSHEET_ID_PATTERN,
    write_all,
)
from xml_out import body_hash, read_header, render_document


# ---- the commands


def run_import(manifest: Path, load_schema: Callable[[], Schema], csv_dir: Path, out_dir: Path) -> int:
    try:
        configs = load_manifest(manifest)
        schema = load_schema()
        trees = resolve_tables(schema, configs)
        tables = [table for tree in trees for table in tree.all_tables()]
        sheets = {table.sheet: read_sheet(table.sheet, csv_dir / f"{table.sheet}{CSV_EXTENSION}") for table in tables}
    except (ManifestError, SchemaError, SheetError) as error:
        print(f"tables: {error}", file=sys.stderr)
        return EXIT_BAD_USAGE
    rows = {table.sheet: read_table(table, sheets[table.sheet]) for table in tables}
    link_rows(trees, rows)
    errors = [error for table in tables for error in rows[table.sheet].errors]
    if errors:
        _print_errors(errors)
        return EXIT_FAILED
    documents = [(out_dir / f"{tree.spec.file}{CONFIG_EXTENSION}", _render(tree, rows)) for tree in trees]
    out_dir.mkdir(parents=True, exist_ok=True)
    write_all(documents)
    return EXIT_PASSED


class UsageError(Exception):
    """A command line that cannot be run; the message says what to change."""


def run_fetch(manifest_path: Path, csv_dir: Path, spreadsheet: str | None, base_url: str, timeout: float) -> int:
    try:
        manifest = read_manifest(manifest_path)
        spreadsheet = spreadsheet or manifest.spreadsheet
        if spreadsheet is None:
            raise UsageError("name the spreadsheet in the manifest ('spreadsheet') or with --spreadsheet")
        if not SPREADSHEET_ID_PATTERN.fullmatch(spreadsheet):
            raise UsageError(f"--spreadsheet must be the id of the spreadsheet's link (letters, digits, '-' and '_'), not {spreadsheet!r}")
        _check_base_url(base_url)
        if not timeout > 0:
            raise UsageError(f"--timeout must be a number of seconds above 0, not {timeout:g}")
    except (ManifestError, UsageError) as error:
        print(f"tables: {error}", file=sys.stderr)
        return EXIT_BAD_USAGE
    sheets: list[tuple[Path, bytes]] = []
    failures: list[FetchError] = []
    for spec in (table for config in manifest.configs for table in walk_specs(config.tables)):
        try:
            sheets.append((csv_dir / f"{spec.sheet}{CSV_EXTENSION}", fetch_sheet(sheet_url(base_url, spreadsheet, spec), timeout, spec.sheet)))
        except FetchError as error:
            failures.append(error)
    if failures:
        for failure in failures:
            print(failure, file=sys.stderr)
        print(f"{len(failures)} sheet(s) could not be fetched, nothing written", file=sys.stderr)
        return EXIT_FAILED
    csv_dir.mkdir(parents=True, exist_ok=True)
    write_all(sheets)
    return EXIT_PASSED


def _check_base_url(base_url: str) -> None:
    parts = urlsplit(base_url)
    if parts.scheme not in ("http", "https") or not parts.hostname:
        raise UsageError(f"--base-url must be an http:// or https:// address, not {base_url!r}")


def _render(tree: ConfigTree, rows: dict[str, TableRows]) -> bytes:
    lists = [(table.spec.field, [row.element for row in rows[table.sheet].rows]) for table in tree.tables]
    return render_document(tree.spec.type, [table.sheet for table in tree.all_tables()], lists)


def run_check(manifest: Path, out_dir: Path) -> int:
    try:
        configs = load_manifest(manifest)
    except ManifestError as error:
        print(f"tables: {error}", file=sys.stderr)
        return EXIT_BAD_USAGE
    problems = []
    for config in configs:
        path = out_dir / f"{config.file}{CONFIG_EXTENSION}"
        try:
            data = path.read_bytes()
        except OSError:
            problems.append(f"{path}: the file is missing, run `tables.py import`")
            continue
        header = read_header(data)
        if header is None:
            problems.append(f"{path}: no generated header, the file was not made by tools/tables")
        elif body_hash(header.body) != header.sha256:
            problems.append(f"{path}: edited by hand, its body no longer matches the hash of the header; change the table and import again")
        else:
            print(f"ok {path}")
    for problem in problems:
        print(problem, file=sys.stderr)
    if not problems:
        print(f"{len(configs)} generated config(s) are as they were written")
    return EXIT_FAILED if problems else EXIT_PASSED


def _print_errors(errors: list[DataError]) -> None:
    for error in errors[:MAX_ERRORS]:
        print(error, file=sys.stderr)
    if len(errors) > MAX_ERRORS:
        print(f"... {len(errors) - MAX_ERRORS} more", file=sys.stderr)
    print(f"{len(errors)} error(s), nothing written", file=sys.stderr)


def _schema_loader(args: argparse.Namespace, parser: argparse.ArgumentParser) -> Callable[[], Schema]:
    """The one way the command line names the schema, as a call that gets it; any other combination is a usage error."""
    by_preset = args.preset is not None or args.game is not None or args.root is not None
    if (args.schema is not None) + (args.exe is not None) + by_preset != 1:
        parser.error("give the schema in exactly one way: --schema FILE, --exe PATH, or --preset P --game G")
    if by_preset:
        if args.preset is None or args.game is None:
            parser.error("--preset and --game go together")
        return lambda: schema_from_preset(args.preset, args.game, args.root, args.startup_timeout)
    if args.exe is not None:
        return lambda: schema_from_game(args.exe, args.startup_timeout)
    return lambda: load_schema_file(args.schema)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)
    fetching = commands.add_parser("fetch", help="download the sheets of the manifest from the Google spreadsheet into the CSV folder")
    fetching.add_argument("--manifest", type=Path, required=True)
    fetching.add_argument("--csv-dir", type=Path, required=True)
    fetching.add_argument("--spreadsheet", help="the id of the spreadsheet's link, instead of the manifest's 'spreadsheet'")
    fetching.add_argument("--base-url", default=SHEETS_BASE_URL, help="instead of Google, for a proxy or a test server")
    fetching.add_argument("--timeout", type=float, default=DEFAULT_FETCH_TIMEOUT, help="seconds to wait for one sheet")
    importing = commands.add_parser("import", help="write the configs from the sheets")
    importing.add_argument("--manifest", type=Path, required=True)
    importing.add_argument("--schema", type=Path, help="the JSON of tools/schema/export_schema.py")
    importing.add_argument("--exe", type=Path, help="a built game, started to give its schema")
    importing.add_argument("--preset", help="the CMake preset that built the game (with --game): the executable is <root>/build/<preset>/bin/<game>")
    importing.add_argument("--game", help="the executable name for --preset, e.g. BagiMahjong")
    importing.add_argument("--root", type=Path, help="the repository whose build folder --preset means (default: the engine's)")
    importing.add_argument("--startup-timeout", type=float, default=DEFAULT_STARTUP_TIMEOUT, help="seconds to wait for the game's control API")
    importing.add_argument("--csv-dir", type=Path, required=True)
    importing.add_argument("--out-dir", type=Path, required=True)
    checking = commands.add_parser("check", help="report a generated config that is missing or was edited by hand")
    checking.add_argument("--manifest", type=Path, required=True)
    checking.add_argument("--out-dir", type=Path, required=True)
    try:
        args = parser.parse_args(argv)
        loader = _schema_loader(args, importing) if args.command == "import" else None
    except SystemExit as stop:
        return int(stop.code or EXIT_PASSED)
    if args.command == "fetch":
        return run_fetch(args.manifest, args.csv_dir, args.spreadsheet, args.base_url, args.timeout)
    if loader is not None:
        return run_import(args.manifest, loader, args.csv_dir, args.out_dir)
    return run_check(args.manifest, args.out_dir)


if __name__ == "__main__":
    sys.exit(main())
