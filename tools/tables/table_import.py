"""The rows of the sheets of a manifest as XML elements, checked in two passes.

First every sheet is read alone (`read_table`): each cell against its column, the ids indexed, the cells that name another row kept with their
address. Then `link_rows` resolves what needs the other sheets: a reference or a parent id must be an id of its target, a map key is used once under
a parent, and the rows of a child table are appended to the elements of their parents in the order of the sheet. All errors of all sheets are kept,
each with its own sheet, so one run lists them all. Standard library only.
"""

import difflib
from dataclasses import dataclass, field

from cells import CellError, CellValue, parse_cell
from csv_table import Row, Sheet, column_letters
from schema_model import Column
from table_tree import ConfigTree, Table
from tables_common import ITEM_ELEMENT, PATH_SEPARATOR
from xml_out import Element, append_list, entry_element, item_element

NEAR_MATCHES = 1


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
class CellText:
    """A cell that names a row of another sheet (a reference, a parent id) or holds a map key, as written to the XML."""

    column: str
    address: str
    values: tuple[str, ...]  # one text, or one per item of a list cell
    listed: bool = False


@dataclass
class RowData:
    element: Element  # an `<item>`, or the `<entry>` of a map of objects
    id: str | None
    refs: list[CellText] = field(default_factory=list)
    parent: CellText | None = None
    key: CellText | None = None
    failed: bool = False  # a cell of the row had an error, so nothing may be built on it


@dataclass
class TableRows:
    rows: list[RowData] = field(default_factory=list)
    errors: list[DataError] = field(default_factory=list)
    ids: dict[str, str] = field(default_factory=dict)  # an id to the address of the cell that first used it
    ids_complete: bool = True  # False when an id cell has an error: a reference to it would only repeat that error


@dataclass(frozen=True)
class RequiredObject:
    """A nested object by value that is `required`: a row must fill a column of it."""

    name: str  # the dotted path
    columns: list[Column]


def read_table(table: Table, sheet: Sheet) -> TableRows:
    """The row of every line of `sheet`, each cell checked alone; what needs another sheet waits for `link_rows`."""
    data = TableRows()
    positions = _match_headers(table, sheet, data.errors)
    if not sheet.headers:
        data.errors.append(DataError(sheet.name, "", "", "the sheet is empty, it needs a header row"))
        data.ids_complete = False
        return data
    objects = _required_objects(table)
    _check_missing_columns(table, sheet, positions, objects, data)
    for number, position in sheet.extra:
        data.errors.append(DataError(sheet.name, f"{column_letters(position)}{number}", "", "a value in a column that has no header"))
    for row in sheet.rows:
        data.rows.append(_read_row(table, sheet, row, positions, objects, data))
    return data


def _read_row(table: Table, sheet: Sheet, row: Row, positions: dict[str, int], objects: list[RequiredObject], data: TableRows) -> RowData:
    values: list[tuple[Column, CellValue]] = []
    parsed = RowData(Element(ITEM_ELEMENT), None)
    for column in table.sheet_columns:
        if column.name not in positions:
            continue
        position = positions[column.name]
        address = row.address(position)
        try:
            value = parse_cell(column, row.cells[position])
        except CellError as error:
            data.errors.append(DataError(sheet.name, address, column.name, str(error)))
            parsed.failed = True
            data.ids_complete = data.ids_complete and column is not table.id_column
            continue
        if value is None:
            if column is table.id_column:
                data.errors.append(DataError(sheet.name, address, column.name, "the id is empty"))
                parsed.failed = True
                data.ids_complete = False
            continue
        if column is table.id_column:
            _record_id(sheet.name, address, column.name, str(value), parsed, data)
        texts = tuple(value) if isinstance(value, list) else (str(value),)
        cell = CellText(column.name, address, texts, isinstance(value, list))
        if column is table.parent_column:
            parsed.parent = cell
        elif column is table.key_column:
            parsed.key = cell
        else:
            values.append((column, value))
            if column.name in table.refs:
                parsed.refs.append(cell)
    empty = _empty_object(objects, positions, row.cells)
    if empty is not None:
        required, first = empty
        parsed.failed = True
        data.errors.append(DataError(sheet.name, row.address(positions[first]), first, _object_message(required, "fill at least one of its columns")))
    parsed.element = entry_element(parsed.key.values[0], values) if parsed.key is not None and table.container == "map" else item_element(values)
    return parsed


def _match_headers(table: Table, sheet: Sheet, errors: list[DataError]) -> dict[str, int]:
    by_name = {column.name: column for column in table.sheet_columns}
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


def _check_missing_columns(table: Table, sheet: Sheet, positions: dict[str, int], objects: list[RequiredObject], data: TableRows) -> None:
    for column in table.columns:
        if column.required and column.name not in positions:
            data.errors.append(DataError(sheet.name, "", column.name, "the sheet has no column for this required field"))
    id_column = table.id_column
    if id_column is not None and id_column.name not in positions:
        data.ids_complete = False
        if not id_column.required:
            data.errors.append(DataError(sheet.name, "", id_column.name, "the sheet has no column for the id"))
    for column, what in ((table.parent_column, "the id of the parent"), (table.key_column, "the key of the map")):
        if column is not None and column.name not in positions:
            data.errors.append(DataError(sheet.name, "", column.name, f"the sheet has no column for {what}"))
    for required in objects:
        if not any(column.name in positions for column in required.columns):
            data.errors.append(DataError(sheet.name, "", required.name, _object_message(required, "the sheet has none of them")))


def _record_id(sheet: str, address: str, column: str, text: str, parsed: RowData, data: TableRows) -> None:
    if text in data.ids:
        data.errors.append(DataError(sheet, address, column, f"duplicate id '{text}', first used at {sheet}!{data.ids[text]}"))
        parsed.failed = True
        return
    data.ids[text] = address
    parsed.id = text


def _required_objects(table: Table) -> list[RequiredObject]:
    """The `required` objects by value of a table, the outermost first. One with a `required` column of its own is left out: that column reports its own cell."""
    paths = sorted({path for column in table.columns for path in column.object_required}, key=len)
    objects = [RequiredObject(PATH_SEPARATOR.join(path), [column for column in table.columns if column.path[: len(path)] == path]) for path in paths]
    return [required for required in objects if not any(column.required for column in required.columns)]


def _empty_object(objects: list[RequiredObject], positions: dict[str, int], cells: tuple[str, ...]) -> tuple[RequiredObject, str] | None:
    """The first required object that has a column in the sheet and no value in any of them in this row, with the first of its columns the sheet has."""
    for required in objects:
        present = [column for column in required.columns if column.name in positions]
        if present and not any(cells[positions[column.name]].strip() for column in present):
            return required, present[0].name
    return None


def _object_message(required: RequiredObject, advice: str) -> str:
    return f"the object '{required.name}' is required, {advice}: {', '.join(column.name for column in required.columns)}"


# ---- what needs more than one sheet


def link_rows(trees: list[ConfigTree], rows: dict[str, TableRows]) -> None:
    """Resolves the references, parent ids and map keys of every row and attaches each child row to the element of its parent."""
    for tree in trees:
        for table in tree.all_tables():
            data = rows[table.sheet]
            children = _ChildRows(table, table.parent, rows[table.parent.sheet]) if table.parent is not None else None
            for row in data.rows:
                for cell in row.refs:
                    _check_reference(table.sheet, cell, table.refs[cell.column], rows, data)
                if children is not None and not row.failed:
                    children.place(row, data)
            if children is not None:
                children.attach()


class _ChildRows:
    """The rows of one child table, grouped under the rows of their parents."""

    def __init__(self, table: Table, parent: Table, parents: TableRows) -> None:
        self.table = table
        self.parent_sheet = parent.sheet
        self.parent_data = parents
        self.parents: dict[str, RowData] = {}
        for parent in parents.rows:
            if parent.id is not None:
                self.parents.setdefault(parent.id, parent)
        self.groups: dict[str, list[RowData]] = {}
        self.first_key: dict[tuple[str, str], str] = {}

    def place(self, row: RowData, data: TableRows) -> None:
        if row.parent is None:
            return
        parent_id = row.parent.values[0]
        if row.key is not None:
            used = (parent_id, row.key.values[0])
            if used in self.first_key:
                message = f"duplicate key '{used[1]}' under {row.parent.column} '{parent_id}', first used at {self.table.sheet}!{self.first_key[used]}"
                data.errors.append(DataError(self.table.sheet, row.key.address, row.key.column, message))
                return
            self.first_key[used] = row.key.address
        if parent_id in self.parents:
            self.groups.setdefault(parent_id, []).append(row)
            return
        message = _unknown_id(parent_id, self.parent_sheet, self.parent_data)
        if message is not None:
            data.errors.append(DataError(self.table.sheet, row.parent.address, row.parent.column, message))

    def attach(self) -> None:
        for parent_id, children in self.groups.items():
            append_list(self.parents[parent_id].element, self.table.spec.field, [child.element for child in children])


def _check_reference(sheet: str, cell: CellText, target: Table, rows: dict[str, TableRows], data: TableRows) -> None:
    for position, text in enumerate(cell.values, start=1):
        message = _unknown_id(text, target.sheet, rows[target.sheet])
        if message is not None:
            prefix = f"item {position}: " if cell.listed else ""
            data.errors.append(DataError(sheet, cell.address, cell.column, prefix + message))


def _unknown_id(text: str, target_sheet: str, target: TableRows) -> str | None:
    """Why `text` is no id of the sheet, or None when it is one, or when the ids of that sheet are not all known (its own error comes first)."""
    if text in target.ids or not target.ids_complete:
        return None
    near = difflib.get_close_matches(text, target.ids, n=NEAR_MATCHES)
    hint = f" (did you mean '{near[0]}'?)" if near else ""
    return f"unknown id '{text}' in {target_sheet}{hint}"
