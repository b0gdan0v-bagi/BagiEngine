#!/usr/bin/env python3
"""Turns the CSV sheets of a game's balance tables into generated, checked XML configs of reflected types, and checks that nobody edited them.

    tables.py import --manifest tables.json --schema schema.json --csv-dir sheets --out-dir config
    tables.py check  --manifest tables.json --out-dir config

`import` checks every cell against the schema JSON of the game (`tools/schema/export_schema.py`; this tool never knows a game type), lists every error
as `<sheet>!<cell> (<column>): <message>` (up to MAX_ERRORS) and writes nothing when there is one. `check` reads the generated header of each config of
the manifest and reports a missing file, a missing header or a body that no longer matches its hash. Exit code: 0 ok, 1 errors in the data or a
hand-edited config, 2 a bad command line, manifest, schema or sheet file. Standard library only.
"""

import argparse
import difflib
import json
import os
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from cells import CellError, parse_cell
from csv_table import Sheet, SheetError, column_letters, read_sheet
from schema_model import Column, Schema, SchemaError, columns_of
from tables_common import CONFIG_EXTENSION, CSV_EXTENSION, EXIT_BAD_USAGE, EXIT_FAILED, EXIT_PASSED, MANIFEST_VERSION, MAX_ERRORS, TEMP_SUFFIX
from xml_out import Element, body_hash, item_element, read_header, render_document

MANIFEST_KEYS = {"version", "configs"}
CONFIG_KEYS = {"file", "type", "tables"}
TABLE_KEYS = {"field", "sheet", "id"}
NEAR_MATCHES = 1


class ManifestError(Exception):
    """The manifest, or what it asks of the schema or the sheets, is unusable; the message says why."""


@dataclass(frozen=True)
class TableSpec:
    field: str
    sheet: str
    id: str | None


@dataclass(frozen=True)
class ConfigSpec:
    file: str
    type: str
    tables: tuple[TableSpec, ...]


@dataclass(frozen=True)
class DataError:
    sheet: str
    address: str  # the cell as a spreadsheet names it; empty for an error of the sheet as a whole
    column: str
    message: str

    def __str__(self) -> str:
        where = f"{self.sheet}!{self.address}" if self.address else self.sheet
        return f"{where} ({self.column}): {self.message}" if self.column else f"{where}: {self.message}"


@dataclass(frozen=True)
class Table:
    spec: TableSpec
    columns: list[Column]
    id_column: Column | None


# ---- the manifest


def load_manifest(path: Path) -> list[ConfigSpec]:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except OSError as error:
        raise ManifestError(f"cannot read the manifest {path}: {error.strerror or error}") from error
    except ValueError as error:
        raise ManifestError(f"the manifest {path} is not JSON: {error}") from error
    _expect_keys(data, MANIFEST_KEYS, "the manifest")
    if data.get("version") != MANIFEST_VERSION:
        raise ManifestError(f"the manifest has version {data.get('version')!r}, this tool reads {MANIFEST_VERSION}")
    configs = data.get("configs")
    if not isinstance(configs, list) or not configs:
        raise ManifestError("the manifest needs a non-empty list 'configs'")
    specs = [_config_spec(entry) for entry in configs]
    files = [spec.file for spec in specs]
    for name in sorted({name for name in files if files.count(name) > 1}):
        raise ManifestError(f"the manifest writes the file '{name}' twice")
    return specs


def _config_spec(entry: Any) -> ConfigSpec:
    _expect_keys(entry, CONFIG_KEYS, "a config of the manifest")
    file = _text(entry, "file", "a config")
    if Path(file).name != file or file.startswith("."):
        raise ManifestError(f"config file '{file}' must be a name without a folder (the file is <out-dir>/{file}{CONFIG_EXTENSION})")
    tables = entry.get("tables")
    if not isinstance(tables, list) or not tables:
        raise ManifestError(f"config '{file}' needs a non-empty list 'tables'")
    specs = tuple(_table_spec(table, file) for table in tables)
    fields = [spec.field for spec in specs]
    for name in sorted({name for name in fields if fields.count(name) > 1}):
        raise ManifestError(f"config '{file}' has two tables for the field '{name}'")
    return ConfigSpec(file, _text(entry, "type", f"config '{file}'"), specs)


def _table_spec(entry: Any, file: str) -> TableSpec:
    where = f"a table of config '{file}'"
    _expect_keys(entry, TABLE_KEYS, where)
    sheet = _text(entry, "sheet", where)
    if Path(sheet).name != sheet:
        raise ManifestError(f"sheet '{sheet}' must be a name without a folder (the file is <csv-dir>/{sheet}{CSV_EXTENSION})")
    id_name = entry.get("id")
    if id_name is not None and (not isinstance(id_name, str) or not id_name):
        raise ManifestError(f"'id' of the table '{sheet}' must be a column name")
    return TableSpec(_text(entry, "field", where), sheet, id_name)


def _expect_keys(value: Any, allowed: set[str], where: str) -> None:
    if not isinstance(value, dict):
        raise ManifestError(f"{where} must be a JSON object")
    unknown = sorted(set(value) - allowed)
    if unknown:
        raise ManifestError(f"{where} has an unknown key '{unknown[0]}', it takes: {', '.join(sorted(allowed))}")


def _text(entry: dict[str, Any], key: str, where: str) -> str:
    value = entry.get(key)
    if not isinstance(value, str) or not value:
        raise ManifestError(f"{where} needs a text '{key}'")
    return value


# ---- the tables of a config against the schema


def resolve_tables(schema: Schema, config: ConfigSpec) -> list[Table]:
    tables = []
    for spec in config.tables:
        try:
            columns = columns_of(schema, config.type, spec.field)
        except SchemaError as error:
            raise ManifestError(f"config '{config.file}': {error}") from error
        id_column = None
        if spec.id is not None:
            id_column = next((column for column in columns if column.name == spec.id), None)
            if id_column is None:
                raise ManifestError(f"table '{spec.sheet}': id '{spec.id}' is not a column of {config.type}.{spec.field}, which has: {', '.join(c.name for c in columns)}")
            if id_column.list_of or id_column.unsupported:
                raise ManifestError(f"table '{spec.sheet}': id '{spec.id}' must be a scalar column")
        tables.append(Table(spec, columns, id_column))
    return tables


# ---- the rows of a sheet


def import_table(table: Table, sheet: Sheet, errors: list[DataError]) -> list[Element]:
    """The `<item>` of every row; every problem of the sheet goes to `errors`."""
    positions = _match_headers(table, sheet, errors)
    if not sheet.headers:
        errors.append(DataError(sheet.name, "", "", "the sheet is empty, it needs a header row"))
        return []
    for column in table.columns:
        if column.required and column.name not in positions:
            errors.append(DataError(sheet.name, "", column.name, "the sheet has no column for this required field"))
    if table.id_column is not None and not table.id_column.required and table.id_column.name not in positions:
        errors.append(DataError(sheet.name, "", table.id_column.name, "the sheet has no column for the id"))
    for row_number, position in sheet.extra:
        errors.append(DataError(sheet.name, f"{column_letters(position)}{row_number}", "", "a value in a column that has no header"))
    elements = []
    first_id_cell: dict[str, str] = {}
    for row in sheet.rows:
        values: list[tuple[Column, str | list[str]]] = []
        for column in table.columns:
            if column.name not in positions:
                continue
            position = positions[column.name]
            address = row.address(position)
            try:
                value = parse_cell(column, row.cells[position])
            except CellError as error:
                errors.append(DataError(sheet.name, address, column.name, str(error)))
                continue
            if column is table.id_column:
                _check_id(table, sheet.name, address, value, first_id_cell, errors)
            if value is not None:
                values.append((column, value))
        elements.append(item_element(values))
    return elements


def _match_headers(table: Table, sheet: Sheet, errors: list[DataError]) -> dict[str, int]:
    by_name = {column.name: column for column in table.columns}
    positions: dict[str, int] = {}
    first_header: dict[str, str] = {}
    for header in sheet.headers:
        if header.name in first_header:
            errors.append(DataError(sheet.name, header.address, header.name, f"duplicate column, the first is {first_header[header.name]}"))
            continue
        first_header[header.name] = header.address
        column = by_name.get(header.name)
        if column is None:
            near = difflib.get_close_matches(header.name, by_name, n=NEAR_MATCHES)
            hint = f" (did you mean '{near[0]}'?)" if near else f", the columns are: {', '.join(by_name)}"
            errors.append(DataError(sheet.name, header.address, header.name, f"unknown column{hint}"))
        elif column.unsupported:
            errors.append(DataError(sheet.name, header.address, header.name, column.unsupported))
        else:
            positions[header.name] = header.index
    return positions


def _check_id(table: Table, sheet: str, address: str, value: str | list[str] | None, first: dict[str, str], errors: list[DataError]) -> None:
    name = table.spec.id or ""
    if value is None:
        errors.append(DataError(sheet, address, name, "the id is empty"))
    elif isinstance(value, str) and value in first:
        errors.append(DataError(sheet, address, name, f"duplicate id '{value}', first used at {sheet}!{first[value]}"))
    elif isinstance(value, str):
        first[value] = address


# ---- the commands


def run_import(manifest: Path, schema_path: Path, csv_dir: Path, out_dir: Path) -> int:
    try:
        configs = load_manifest(manifest)
        schema = _load_schema(schema_path)
        resolved = [(config, resolve_tables(schema, config)) for config in configs]
        sheets = {table.spec.sheet: read_sheet(table.spec.sheet, csv_dir / f"{table.spec.sheet}{CSV_EXTENSION}") for _, tables in resolved for table in tables}
    except (ManifestError, SchemaError, SheetError) as error:
        print(f"tables: {error}", file=sys.stderr)
        return EXIT_BAD_USAGE
    errors: list[DataError] = []
    documents: list[tuple[Path, bytes]] = []
    for config, tables in resolved:
        rendered = [(table.spec.field, import_table(table, sheets[table.spec.sheet], errors)) for table in tables]
        document = render_document(config.type, [table.spec.sheet for table in tables], rendered)
        documents.append((out_dir / f"{config.file}{CONFIG_EXTENSION}", document))
    if errors:
        _print_errors(errors)
        return EXIT_FAILED
    out_dir.mkdir(parents=True, exist_ok=True)
    for path, document in documents:
        _write_atomically(path, document)
        print(f"wrote {path}")
    return EXIT_PASSED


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
    for problem in problems:
        print(problem, file=sys.stderr)
    if not problems:
        print(f"{len(configs)} generated config(s) are as they were written")
    return EXIT_FAILED if problems else EXIT_PASSED


def _load_schema(path: Path) -> Schema:
    try:
        return Schema(json.loads(path.read_text(encoding="utf-8")))
    except OSError as error:
        raise SchemaError(f"cannot read the schema {path}: {error.strerror or error}") from error
    except ValueError as error:
        raise SchemaError(f"the schema {path} is not JSON: {error}") from error


def _print_errors(errors: list[DataError]) -> None:
    for error in errors[:MAX_ERRORS]:
        print(error, file=sys.stderr)
    if len(errors) > MAX_ERRORS:
        print(f"... {len(errors) - MAX_ERRORS} more", file=sys.stderr)
    print(f"{len(errors)} error(s), nothing written", file=sys.stderr)


def _write_atomically(path: Path, data: bytes) -> None:
    temp = path.with_name(path.name + TEMP_SUFFIX)
    try:
        temp.write_bytes(data)
        os.replace(temp, path)
    finally:
        temp.unlink(missing_ok=True)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)
    importing = commands.add_parser("import", help="write the configs from the sheets")
    importing.add_argument("--manifest", type=Path, required=True)
    importing.add_argument("--schema", type=Path, required=True, help="the JSON of tools/schema/export_schema.py")
    importing.add_argument("--csv-dir", type=Path, required=True)
    importing.add_argument("--out-dir", type=Path, required=True)
    checking = commands.add_parser("check", help="report a generated config that is missing or was edited by hand")
    checking.add_argument("--manifest", type=Path, required=True)
    checking.add_argument("--out-dir", type=Path, required=True)
    try:
        args = parser.parse_args(argv)
    except SystemExit as stop:
        return int(stop.code or EXIT_PASSED)
    if args.command == "import":
        return run_import(args.manifest, args.schema, args.csv_dir, args.out_dir)
    return run_check(args.manifest, args.out_dir)


if __name__ == "__main__":
    sys.exit(main())
