"""A sheet exported as CSV: its columns, its rows and the spreadsheet address of every cell.

UTF-8 with or without a BOM, LF or CRLF line ends, a quoted cell may hold a newline. The first record is the header. A column whose header is empty
or starts with COMMENT_PREFIX is a note for the designer and is left out. A row that is blank in every column is skipped. A row is a record, counted
as a spreadsheet counts it (the header is row 1, a cell with a newline is still one row), so an address names the cell the designer sees.
Standard library only. `write_sheet` is the other direction: UTF-8 without a BOM, LF line ends, a cell quoted only when it holds a comma, a quote or a line break
(the csv module's writer leaves a lone CR unquoted, which the reader then takes for a line end).
"""

import csv
from dataclasses import dataclass
from pathlib import Path

from tables_common import COMMENT_PREFIX

LETTERS = 26
FIRST_LETTER = ord("A")
HEADER_ROW = 1
CELL_QUOTED_CHARS = (",", '"', "\n", "\r")
CELL_QUOTE = '"'
LINE_END = "\n"
CELL_SIZE_LIMIT = 1 << 24  # the csv module's default (128 KiB) is too small for a long text cell
csv.field_size_limit(CELL_SIZE_LIMIT)


class SheetError(Exception):
    """The sheet file cannot be read at all; the message says why."""


@dataclass(frozen=True)
class Header:
    name: str
    index: int  # the position in the file, from 0

    @property
    def address(self) -> str:
        return cell_address(self.index, HEADER_ROW)


@dataclass(frozen=True)
class Row:
    number: int  # the row of the file, the header being 1
    cells: tuple[str, ...]  # by position in the file, as many as the header has

    def address(self, index: int) -> str:
        return cell_address(index, self.number)


@dataclass(frozen=True)
class Sheet:
    name: str
    headers: tuple[Header, ...]  # the columns that are imported, in file order
    rows: tuple[Row, ...]
    extra: tuple[tuple[int, int], ...] = ()  # (row number, position) of a value that is past the last header


def column_letters(index: int) -> str:
    """The spreadsheet letters of a position from 0: A, B, ..., Z, AA."""
    letters = ""
    index += 1
    while index > 0:
        index, remainder = divmod(index - 1, LETTERS)
        letters = chr(FIRST_LETTER + remainder) + letters
    return letters


def cell_address(index: int, row: int) -> str:
    return f"{column_letters(index)}{row}"


def read_sheet(name: str, path: Path) -> Sheet:
    """The sheet `name` from the CSV file `path`."""
    try:
        with path.open(encoding="utf-8-sig", newline="") as stream:
            records = list(csv.reader(stream))
    except OSError as error:
        raise SheetError(f"cannot read {path}: {error.strerror or error}") from error
    except UnicodeDecodeError as error:
        raise SheetError(f"{path} is not UTF-8 text: {error.reason} at byte {error.start}") from error
    except csv.Error as error:
        raise SheetError(f"{path} is not a CSV file: {error}") from error
    if not records:
        return Sheet(name, (), ())
    header_cells = [cell.strip() for cell in records[0]]
    headers = tuple(Header(text, index) for index, text in enumerate(header_cells) if text and not text.startswith(COMMENT_PREFIX))
    rows: list[Row] = []
    extra: list[tuple[int, int]] = []
    for number, record in enumerate(records[1:], start=HEADER_ROW + 1):
        if not any(cell.strip() for cell in record):
            continue
        cells = tuple(record[: len(header_cells)]) + ("",) * (len(header_cells) - len(record))
        rows.append(Row(number, cells))
        extra.extend((number, position) for position in range(len(header_cells), len(record)) if record[position].strip())
    return Sheet(name, headers, tuple(rows), tuple(extra))


def write_sheet(headers: list[str], rows: list[list[str]]) -> bytes:
    """The bytes of a sheet file: the header record, then a record per row; `read_sheet` reads back the same cells."""
    records = [headers, *rows]
    return "".join(",".join(_quoted(cell) for cell in record) + LINE_END for record in records).encode("utf-8")


def _quoted(cell: str) -> str:
    if not any(char in cell for char in CELL_QUOTED_CHARS):
        return cell
    return CELL_QUOTE + cell.replace(CELL_QUOTE, CELL_QUOTE * 2) + CELL_QUOTE
