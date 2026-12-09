"""The manifest of a game's tables (`tables.json`): what it says, before the schema or a sheet is looked at.

A config names a file and a reflected root type; a table names a list field of it, a sheet, an optional `id` column, `refs` (a column to the sheet of
the table whose id it holds) and `children` (the tables of a list or a map of objects inside each row). A child also names the column of its sheet
that holds its parent's id (`parent`) and, for a map, the column that holds the map key (`key`). Everything that needs the schema is checked in
table_tree.py. The manifest may also name the Google spreadsheet (`spreadsheet`, the id of its link, no secret) and the tab of each table (`gid`) for
`tables.py fetch`; `import` and `check` never look at them. Standard library only.
"""

import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from tables_common import CONFIG_EXTENSION, CSV_EXTENSION, GID_PATTERN, MANIFEST_VERSION, SPREADSHEET_ID_PATTERN

MANIFEST_KEYS = {"version", "configs", "spreadsheet"}
CONFIG_KEYS = {"file", "type", "tables"}
TABLE_KEYS = {"field", "sheet", "id", "refs", "children", "gid"}
CHILD_KEYS = TABLE_KEYS | {"parent", "key"}


class ManifestError(Exception):
    """The manifest, or what it asks of the schema or the sheets, is unusable; the message says why."""


@dataclass(frozen=True)
class TableSpec:
    field: str
    sheet: str
    id: str | None
    refs: dict[str, str] = field(default_factory=dict)  # column -> the sheet whose ids it holds
    children: tuple["TableSpec", ...] = ()
    parent: str | None = None  # a child: the column of its sheet that holds the id of the parent row
    key: str | None = None  # a child that is a map: the column that holds the key
    gid: str | None = None  # the tab of the spreadsheet that holds the sheet, digits; without it the tab is found by the name of the sheet


@dataclass(frozen=True)
class ConfigSpec:
    file: str
    type: str
    tables: tuple[TableSpec, ...]


def walk_specs(tables: tuple[TableSpec, ...]) -> list[TableSpec]:
    """Every table of the tree: a table, then its children, depth first, in the order of the manifest."""
    found: list[TableSpec] = []
    for table in tables:
        found.append(table)
        found.extend(walk_specs(table.children))
    return found


@dataclass(frozen=True)
class Manifest:
    configs: list[ConfigSpec]
    spreadsheet: str | None = None  # the id of the Google spreadsheet the sheets are fetched from


def load_manifest(path: Path) -> list[ConfigSpec]:
    return read_manifest(path).configs


def read_manifest(path: Path) -> Manifest:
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
    twice = _repeated([spec.file for spec in specs])
    if twice:
        raise ManifestError(f"the manifest writes the file {_quoted(twice)} twice")
    sheets = _repeated([table.sheet for spec in specs for table in walk_specs(spec.tables)])
    if sheets:
        raise ManifestError(f"the sheet {_quoted(sheets)} is used by two tables of the manifest, a sheet is one table")
    gids = [table for spec in specs for table in walk_specs(spec.tables) if table.gid is not None]
    for table in gids:
        twin = next(other for other in gids if other.gid == table.gid)
        if twin is not table:
            raise ManifestError(f"the gid '{table.gid}' is used by the tables '{twin.sheet}' and '{table.sheet}', a tab is one table")
    return Manifest(specs, _spreadsheet(data))


def _spreadsheet(data: dict[str, Any]) -> str | None:
    spreadsheet = data.get("spreadsheet")
    if spreadsheet is None:
        return None
    if not isinstance(spreadsheet, str) or not SPREADSHEET_ID_PATTERN.fullmatch(spreadsheet):
        raise ManifestError(f"'spreadsheet' of the manifest must be the id of the spreadsheet's link (letters, digits, '-' and '_'), not {spreadsheet!r}")
    return spreadsheet


def _gid(entry: dict[str, Any], sheet: str) -> str | None:
    gid = entry.get("gid")
    if gid is None:
        return None
    if isinstance(gid, int) and not isinstance(gid, bool) and gid >= 0:
        return str(gid)
    if not isinstance(gid, str) or not GID_PATTERN.fullmatch(gid):
        raise ManifestError(f"'gid' of the table '{sheet}' must be the number of the tab (digits, as text or a number), not {gid!r}")
    return gid


def _config_spec(entry: Any) -> ConfigSpec:
    _expect_keys(entry, CONFIG_KEYS, "a config of the manifest")
    file = _text(entry, "file", "a config")
    if Path(file).name != file or file.startswith("."):
        raise ManifestError(f"config file '{file}' must be a name without a folder (the file is <out-dir>/{file}{CONFIG_EXTENSION})")
    tables = entry.get("tables")
    if not isinstance(tables, list) or not tables:
        raise ManifestError(f"config '{file}' needs a non-empty list 'tables'")
    specs = tuple(_table_spec(table, f"a table of config '{file}'") for table in tables)
    twice = _repeated([spec.field for spec in specs])
    if twice:
        raise ManifestError(f"config '{file}' has two tables for the field {_quoted(twice)}")
    return ConfigSpec(file, _text(entry, "type", f"config '{file}'"), specs)


def _table_spec(entry: Any, where: str, child: bool = False) -> TableSpec:
    _expect_keys(entry, CHILD_KEYS if child else TABLE_KEYS, where)
    sheet = _text(entry, "sheet", where)
    if Path(sheet).name != sheet:
        raise ManifestError(f"sheet '{sheet}' must be a name without a folder (the file is <csv-dir>/{sheet}{CSV_EXTENSION})")
    id_name = entry.get("id")
    if id_name is not None and (not isinstance(id_name, str) or not id_name):
        raise ManifestError(f"'id' of the table '{sheet}' must be a column name")
    parent = _text(entry, "parent", where) if child else None
    key = entry.get("key")
    if key is not None and (not isinstance(key, str) or not key):
        raise ManifestError(f"'key' of the table '{sheet}' must be a column name")
    if parent is not None and parent == key:
        raise ManifestError(f"table '{sheet}': 'parent' and 'key' name the same column '{parent}', they are two columns")
    children = tuple(_table_spec(table, f"a child table of '{sheet}'", child=True) for table in _list(entry, "children", sheet))
    twice = _repeated([table.field for table in children])
    if twice:
        raise ManifestError(f"table '{sheet}' has two children for the field {_quoted(twice)}")
    return TableSpec(_text(entry, "field", where), sheet, id_name, _refs(entry, sheet), children, parent, key, _gid(entry, sheet))


def _refs(entry: dict[str, Any], sheet: str) -> dict[str, str]:
    refs = entry.get("refs", {})
    if not isinstance(refs, dict) or not all(isinstance(column, str) and column and isinstance(target, str) and target for column, target in refs.items()):
        raise ManifestError(f"'refs' of the table '{sheet}' must be an object of column name to the sheet whose ids it holds")
    return refs


def _list(entry: dict[str, Any], key: str, sheet: str) -> list[Any]:
    value = entry.get(key, [])
    if not isinstance(value, list) or (key in entry and not value):
        raise ManifestError(f"'{key}' of the table '{sheet}' must be a non-empty list")
    return value


def _repeated(names: list[str]) -> list[str]:
    return sorted({name for name in names if names.count(name) > 1})


def _quoted(names: list[str]) -> str:
    return ", ".join(f"'{name}'" for name in names)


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
