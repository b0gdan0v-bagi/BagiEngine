"""One cell of a sheet, checked against its column and turned into the text the XML serializers write.

The checks are no more lenient than the engine's strict values (`XmlDeserializer::SetStrictValues`, tests/BECore/XmlStrictValuesTest.cpp): an integer is
digits with an optional sign and fits its width (`3.0`, `1e3` and `1,000` are errors), a float is a finite number, a bool is `true`, `false`, `1` or `0`
in any case (so a spreadsheet's `TRUE` works), an enum is one of its names exactly. The `range` of the field is checked on the number, on every item of
a list. A cell is trimmed first, strings too. An empty cell is no value: an error for a `required` column, else None, and the field keeps its default.
A map of scalars is one cell, `key=value;key=value`: the first `=` of an item splits it (a value may hold more), a key is checked as its kind and
not repeated, a value as the column's kind and range. Standard library only.
"""

import math
import re
from dataclasses import dataclass

from schema_model import Column
from tables_common import INTEGER_KINDS, LIST_SEPARATOR, MAP_ASSIGN

INTEGER_LIMITS = {
    "int8": (-(2**7), 2**7 - 1),
    "int16": (-(2**15), 2**15 - 1),
    "int32": (-(2**31), 2**31 - 1),
    "int64": (-(2**63), 2**63 - 1),
    "uint8": (0, 2**8 - 1),
    "uint16": (0, 2**16 - 1),
    "uint32": (0, 2**32 - 1),
    "uint64": (0, 2**64 - 1),
}
FLOAT_MAX = 3.4028234663852886e38  # the largest finite float; the XML reader refuses what overflows it
INTEGER_PATTERN = re.compile(r"[+-]?[0-9]+")
THOUSANDS_PATTERN = re.compile(r"[+-]?[0-9]{1,3}([ ,'][0-9]{3})+")
NUMBER_PATTERN = re.compile(r"[+-]?([0-9]+\.?[0-9]*|\.[0-9]+)([eE][+-]?[0-9]+)?")
DECIMAL_COMMA_PATTERN = re.compile(r"[+-]?[0-9]*,[0-9]+")
BOOL_SPELLINGS = {"true": "true", "1": "true", "false": "false", "0": "false"}
INTEGRAL_FLOAT_LIMIT = 1e15  # below this a float with no fraction is written without ".0"
XML_FORBIDDEN = re.compile("[\x00-\x08\x0b\x0c\x0e-\x1f￾￿]")  # what XML 1.0 cannot hold, even escaped


class CellError(Exception):
    """A cell the column does not accept; the message says what was wrong and what was expected."""


@dataclass(frozen=True)
class MapCell:
    """The items of a map cell as XML text, in the order of the cell: (key, value) pairs."""

    entries: tuple[tuple[str, str], ...]


CellValue = str | list[str] | MapCell


def parse_cell(column: Column, text: str) -> CellValue | None:
    """The value of `text` in `column` as XML text (a list column: one text per item, a map column: a MapCell), or None when the cell is empty; CellError otherwise."""
    if column.unsupported:
        raise CellError(column.unsupported)
    text = text.strip()
    if not text:
        if column.required:
            raise CellError("a value is required")
        return None
    if column.map_of:
        return _parse_map(column, text)
    if not column.list_of:
        return _parse_value(column, text)
    items: list[str] = []
    for position, item in enumerate(_split_items(text), start=1):
        try:
            items.append(_parse_value(column, item))
        except CellError as error:
            raise CellError(f"item {position}: {error}") from error
    return items


def parse_key(kind: str, values: tuple[str, ...], text: str) -> str:
    """A trimmed map key of `kind` (a string, an integer, an enum with the names `values`, a bool) as XML text, the key rules of a map cell.

    A child table's key column is read by `parse_cell` with the key's kind (it also trims and handles an empty cell, which is an error there); both end in
    the same `_parse_*` helpers, so one text is a key in both or in neither (tests/test_cells.py)."""
    if kind == "string":
        return _parse_string(text)
    if kind == "bool":
        return _parse_bool(text)
    if kind == "enum":
        return _parse_enum(values, text)
    return str(_parse_integer(kind, text))


def _split_items(text: str) -> list[str]:
    """The trimmed items of a list or map cell; an empty item is an error that says its position."""
    items = [item.strip() for item in text.split(LIST_SEPARATOR)]
    for position, item in enumerate(items, start=1):
        if not item:
            raise CellError(f"item {position} is empty (items are separated by '{LIST_SEPARATOR}', no empty item and no trailing '{LIST_SEPARATOR}')")
    return items


def _parse_map(column: Column, text: str) -> MapCell:
    entries: list[tuple[str, str]] = []
    first_at: dict[str, int] = {}
    for position, item in enumerate(_split_items(text), start=1):
        key_text, assign, value_text = item.partition(MAP_ASSIGN)
        if not assign:
            raise CellError(f"item {position}: '{item}' needs key{MAP_ASSIGN}value")
        key_text, value_text = key_text.strip(), value_text.strip()
        if not key_text:
            raise CellError(f"item {position}: the key is empty, write key{MAP_ASSIGN}value")
        if not value_text:
            raise CellError(f"item {position}: the value of '{key_text}' is empty, write key{MAP_ASSIGN}value")
        try:
            key = parse_key(column.key_kind, column.key_values, key_text)
        except CellError as error:
            raise CellError(f"item {position}: key: {error}") from error
        if key in first_at:
            raise CellError(f"item {position}: duplicate key '{key}', first at item {first_at[key]}")
        first_at[key] = position
        try:
            entries.append((key, _parse_value(column, value_text)))
        except CellError as error:
            raise CellError(f"item {position}: value: {error}") from error
    return MapCell(tuple(entries))


def _parse_value(column: Column, text: str) -> str:
    kind = column.kind
    if kind == "string":
        return _parse_string(text)
    if kind == "bool":
        return _parse_bool(text)
    if kind == "enum":
        return _parse_enum(column.values, text)
    if kind in INTEGER_KINDS:
        number: int | float = _parse_integer(kind, text)
        written = str(number)
    else:
        number = _parse_float(kind, text)
        written = _write_float(number)
    _check_range(column, number)
    return written


def _parse_string(text: str) -> str:
    forbidden = XML_FORBIDDEN.search(text)
    if forbidden:
        raise CellError(f"the text holds the control character U+{ord(forbidden.group()):04X}, which XML cannot hold")
    return text


def _parse_bool(text: str) -> str:
    spelling = BOOL_SPELLINGS.get(text.lower())
    if spelling is None:
        raise CellError(f"'{text}' is not a bool, expected true, false, 1 or 0")
    return spelling


def _parse_enum(values: tuple[str, ...], text: str) -> str:
    if text not in values:
        raise CellError(f"'{text}' is not a value of the enum, expected one of: {', '.join(values)}")
    return text


def _parse_integer(kind: str, text: str) -> int:
    if not INTEGER_PATTERN.fullmatch(text):
        if THOUSANDS_PATTERN.fullmatch(text):
            raise CellError(f"'{text}' has a thousands separator, write the digits only")
        raise CellError(f"'{text}' is not an integer, expected {kind} digits with an optional sign (no decimals, no exponent)")
    value = int(text)
    low, high = INTEGER_LIMITS[kind]
    if not low <= value <= high:
        raise CellError(f"{value} does not fit {kind}, which holds {low} to {high}")
    return value


def _parse_float(kind: str, text: str) -> float:
    if DECIMAL_COMMA_PATTERN.fullmatch(text):
        raise CellError(f"'{text}' has a decimal comma, write it with a point (a sheet in a locale with a decimal point exports so)")
    if not NUMBER_PATTERN.fullmatch(text):
        raise CellError(f"'{text}' is not a number, expected a finite decimal such as 1.5 or 2e-3 (no nan, no inf)")
    value = float(text)
    limit = FLOAT_MAX if kind == "float" else math.inf
    if not math.isfinite(value) or abs(value) > limit:
        raise CellError(f"'{text}' is too large for {kind}")
    return value


def _write_float(value: float) -> str:
    if value == int(value) and abs(value) < INTEGRAL_FLOAT_LIMIT:
        return str(int(value))
    return repr(value)


def _check_range(column: Column, number: int | float) -> None:
    if column.range is None:
        return
    low, high = column.range
    if number < low:
        raise CellError(f"{_write_bound(number)} is below the range [{_write_bound(low)}, {_write_bound(high)}]")
    if number > high:
        raise CellError(f"{_write_bound(number)} is above the range [{_write_bound(low)}, {_write_bound(high)}]")


def _write_bound(number: int | float) -> str:
    return str(number) if isinstance(number, int) else _write_float(number)
