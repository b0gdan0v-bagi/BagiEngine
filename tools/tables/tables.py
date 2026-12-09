#!/usr/bin/env python3
"""Turns the CSV sheets of a game's balance tables into generated, checked XML configs of reflected types, and checks that nobody edited them.

    tables.py fetch  --manifest tables.json --csv-dir sheets [--spreadsheet ID] [--base-url URL] [--timeout SECONDS]
    tables.py import --manifest tables.json --csv-dir sheets --out-dir config  (--schema schema.json | --exe BUILT_GAME | --preset P --game G [--root R])
    tables.py export --manifest tables.json --out-dir config --csv-dir sheets  (the schema source of `import`) [--force]
    tables.py check  --manifest tables.json --out-dir config  [--csv-dir sheets  (the schema source of `import`)]

`fetch` downloads every sheet of the manifest from the Google spreadsheet it names (shared as "Anyone with the link: Viewer") into the CSV folder, all or
none, so the folder is the offline copy `import` reads; `import` never touches the network. `import` checks every cell against the schema of the
game, a JSON file or the built game asked for it (`tools/schema/export_schema.py`, `--startup-timeout SECONDS`; this tool never knows a game type),
lists every error as `<sheet>!<cell> (<column>): <message>` (up to MAX_ERRORS) and writes nothing when there is one. `check` reads the generated
header of each config of the manifest, prints `ok <path>` for a good one and reports a missing file, a missing header or a body that no longer
matches its hash; with `--csv-dir` and a schema source it also imports the sheets in memory and reports a config that is not what they give now
("stale": a sheet changed without a re-import), so a CI that holds the sheets and a schema file catches it. `export` is the way back: it reads the
config files of the manifest and writes one CSV sheet per table, in the cell forms `import` reads, and only what `import` reads back as the same
value (every other value, and every attribute or element no column claims, is an error named `<file>.xml: <place in the XML>: <message>`); a sheet
that already exists is replaced only with `--force`, since the designer's notes and column order are not in the config. Exit code: 0 ok, 1 errors in
the data (a config `export` cannot write as sheets, a sheet in the way), a hand-edited or stale config or a sheet that could not be fetched, 2 a bad
command line (`--csv-dir` without a schema source or the reverse is one), manifest, schema (also a game that cannot give it), sheet file or config
file that is missing or not XML. Standard library only.
"""

import argparse
import sys
from collections.abc import Callable, Sequence
from pathlib import Path
from urllib.parse import urlsplit

from csv_table import SheetError, read_sheet, write_sheet
from fetch import FetchError, fetch_sheet, sheet_url
from manifest import ManifestError, load_manifest, read_manifest, walk_specs
from schema_model import Schema, SchemaError
from schema_source import DEFAULT_STARTUP_TIMEOUT, load_schema_file, schema_from_game, schema_from_preset
from table_export import ConfigFileError, ExportError, export_config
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


def build_documents(
    manifest: Path, load_schema: Callable[[], Schema], csv_dir: Path, out_dir: Path, outcome: str
) -> tuple[int, list[tuple[Path, bytes]]]:
    """What `import` writes for the sheets in `csv_dir`: an exit code and, when it is 0, one (path, bytes) per config of the manifest.

    The one pipeline of `import` and of the stale check of `check`, so the two cannot disagree about what a sheet gives. The problems are printed
    here, the count line ending with `outcome`."""
    try:
        configs = load_manifest(manifest)
        schema = load_schema()
        trees = resolve_tables(schema, configs)
        tables = [table for tree in trees for table in tree.all_tables()]
        sheets = {table.sheet: read_sheet(table.sheet, csv_dir / f"{table.sheet}{CSV_EXTENSION}") for table in tables}
    except (ManifestError, SchemaError, SheetError) as error:
        print(f"tables: {error}", file=sys.stderr)
        return EXIT_BAD_USAGE, []
    rows = {table.sheet: read_table(table, sheets[table.sheet]) for table in tables}
    link_rows(trees, rows)
    errors = [error for table in tables for error in rows[table.sheet].errors]
    if errors:
        _print_errors(errors, outcome)
        return EXIT_FAILED, []
    return EXIT_PASSED, [(out_dir / f"{tree.spec.file}{CONFIG_EXTENSION}", _render(tree, rows)) for tree in trees]


def run_import(manifest: Path, load_schema: Callable[[], Schema], csv_dir: Path, out_dir: Path) -> int:
    code, documents = build_documents(manifest, load_schema, csv_dir, out_dir, "nothing written")
    if code != EXIT_PASSED:
        return code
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


def run_check(manifest: Path, out_dir: Path, sheets: tuple[Path, Callable[[], Schema]] | None = None) -> int:
    """`sheets` is the CSV folder and the schema source of the stale check; without it only the hash of each config is checked."""
    expected: dict[Path, bytes] = {}
    if sheets is not None:
        code, documents = build_documents(manifest, sheets[1], sheets[0], out_dir, "nothing to compare the configs with")
        if code != EXIT_PASSED:
            return code
        expected = dict(documents)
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
        elif sheets is not None and data != expected[path]:
            problems.append(f"{path}: stale, the sheets in {sheets[0]} give another config; run `tables.py import`")
        else:
            print(f"ok {path}")
    for problem in problems:
        print(problem, file=sys.stderr)
    if not problems:
        print(f"{len(configs)} generated config(s) are as they were written")
    return EXIT_FAILED if problems else EXIT_PASSED


def run_export(manifest: Path, load_schema: Callable[[], Schema], out_dir: Path, csv_dir: Path, force: bool) -> int:
    try:
        configs = load_manifest(manifest)
        schema = load_schema()
        trees = resolve_tables(schema, configs)
    except (ManifestError, SchemaError) as error:
        print(f"tables: {error}", file=sys.stderr)
        return EXIT_BAD_USAGE
    errors: list[ExportError] = []
    files: list[str] = []
    sheets: list[tuple[Path, bytes]] = []
    for tree in trees:
        name = f"{tree.spec.file}{CONFIG_EXTENSION}"
        try:
            exported = export_config(tree, (out_dir / name).read_bytes(), name)
        except OSError as error:
            files.append(f"tables: cannot read {out_dir / name}: {error.strerror or error}")
            continue
        except ConfigFileError as error:
            files.append(f"tables: {error}")
            continue
        errors.extend(exported.errors)
        sheets.extend((csv_dir / f"{sheet.name}{CSV_EXTENSION}", write_sheet(sheet.headers, sheet.rows)) for sheet in exported.sheets)
    if files:
        print("\n".join(files), file=sys.stderr)
        return EXIT_BAD_USAGE
    if errors:
        _print_errors(errors, "nothing written")
        return EXIT_FAILED
    in_the_way = [path for path, _ in sheets if path.exists()]
    if in_the_way and not force:
        print("\n".join(f"{path}: the sheet exists" for path in in_the_way), file=sys.stderr)
        print(f"{len(in_the_way)} sheet(s) would be replaced, nothing written; --force replaces them", file=sys.stderr)
        print("(the designer's notes and column order are not in the config and are lost)", file=sys.stderr)
        return EXIT_FAILED
    csv_dir.mkdir(parents=True, exist_ok=True)
    write_all(sheets)
    return EXIT_PASSED


def _print_errors(errors: Sequence[object], outcome: str) -> None:
    for error in errors[:MAX_ERRORS]:
        print(error, file=sys.stderr)
    if len(errors) > MAX_ERRORS:
        print(f"... {len(errors) - MAX_ERRORS} more", file=sys.stderr)
    print(f"{len(errors)} error(s), {outcome}", file=sys.stderr)


def _add_schema_arguments(parser: argparse.ArgumentParser) -> None:
    """The ways to name the schema, the same for every command that needs one."""
    parser.add_argument("--schema", type=Path, help="the JSON of tools/schema/export_schema.py")
    parser.add_argument("--exe", type=Path, help="a built game, started to give its schema")
    parser.add_argument("--preset", help="the CMake preset that built the game (with --game): the executable is <root>/build/<preset>/bin/<game>")
    parser.add_argument("--game", help="the executable name for --preset, e.g. BagiMahjong")
    parser.add_argument("--root", type=Path, help="the repository whose build folder --preset means (default: the engine's)")
    parser.add_argument("--startup-timeout", type=float, default=DEFAULT_STARTUP_TIMEOUT, help="seconds to wait for the game's control API (ignored with --schema)")


def _names_schema(args: argparse.Namespace) -> bool:
    return any(value is not None for value in (args.schema, args.exe, args.preset, args.game, args.root))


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


def _needs_schema(args: argparse.Namespace) -> bool:
    """`import` and `export` always read the schema, `check` only for the stale check, which `--csv-dir` asks for."""
    return args.command in ("import", "export") or (args.command == "check" and args.csv_dir is not None)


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
    _add_schema_arguments(importing)
    importing.add_argument("--csv-dir", type=Path, required=True)
    importing.add_argument("--out-dir", type=Path, required=True)
    exporting = commands.add_parser("export", help="write the sheets from the configs, the way back of import")
    exporting.add_argument("--manifest", type=Path, required=True)
    _add_schema_arguments(exporting)
    exporting.add_argument("--out-dir", type=Path, required=True, help="the folder of the config files that are read")
    exporting.add_argument("--csv-dir", type=Path, required=True, help="the folder the sheets are written to")
    exporting.add_argument("--force", action="store_true", help="replace a sheet that exists")
    checking = commands.add_parser("check", help="report a generated config that is missing, edited by hand or (with --csv-dir) stale")
    checking.add_argument("--manifest", type=Path, required=True)
    checking.add_argument("--out-dir", type=Path, required=True)
    checking.add_argument("--csv-dir", type=Path, help="the sheets: also report a config that is not what `import` writes from them now (needs a schema source)")
    _add_schema_arguments(checking)
    try:
        args = parser.parse_args(argv)
        loader = _schema_loader(args, {"import": importing, "export": exporting, "check": checking}[args.command]) if _needs_schema(args) else None
        if args.command == "check" and loader is None and _names_schema(args):
            checking.error("a schema source is for the stale check: add --csv-dir")
    except SystemExit as stop:
        return int(stop.code or EXIT_PASSED)
    if args.command == "fetch":
        return run_fetch(args.manifest, args.csv_dir, args.spreadsheet, args.base_url, args.timeout)
    if args.command == "export":
        return run_export(args.manifest, loader, args.out_dir, args.csv_dir, args.force)
    if args.command == "import":
        return run_import(args.manifest, loader, args.csv_dir, args.out_dir)
    return run_check(args.manifest, args.out_dir, (args.csv_dir, loader) if loader is not None else None)


if __name__ == "__main__":
    sys.exit(main())
