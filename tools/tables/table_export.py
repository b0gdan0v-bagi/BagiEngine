"""A generated (or hand-written) config read back into the cells of its sheets: the inverse of `table_import` and `xml_out`.

The rule is that **a value is exported only when the import reads the cell back as the same value**, and that nothing is consumed silently. So a text
the import would trim, split or refuse (a string with a leading space, `;` in a list item, `=` in a map key, an empty text that is present, a value
outside its `range`) is an error that names the place in the XML, and so is every attribute and element that no column or child table of the manifest
claims (a field the tool cannot import, a typo, a list the import would not write because it is empty). A value of another kind that has several
spellings comes back in the form the import writes (`TRUE` of a sheet is `true`, `+5` is `5`): the cell is `parse_cell` of the XML text, and the cell
is parsed once more to be sure it reads back as itself. Errors are collected, never raised; the caller writes nothing when there is one.

The XML is read with the standard library parser (`xml.etree`) after a file with a `<!DOCTYPE` is refused, since it would expand entities.
A place is a path through the document such as `units[3]/levels[1]/@hp`: a row is its field and its position among the rows (from 1), `@` an attribute.
Standard library only.
"""

import xml.etree.ElementTree as ET
from dataclasses import dataclass, field

from cells import CellError, MapCell, parse_cell
from schema_model import Column
from table_tree import ConfigTree, Table
from tables_common import ENTRY_ELEMENT, ITEM_ELEMENT, KEY_ATTRIBUTE, LIST_SEPARATOR, MAP_ASSIGN, PATH_SEPARATOR, VALUE_NAME

DOCTYPE = b"<!DOCTYPE"


class ConfigFileError(Exception):
    """The config file cannot be read as XML at all; the message says why."""


@dataclass(frozen=True)
class ExportError:
    file: str
    place: str  # the path through the XML, empty for the file as a whole
    message: str

    def __str__(self) -> str:
        return f"{self.file}: {self.place}: {self.message}" if self.place else f"{self.file}: {self.message}"


@dataclass(frozen=True)
class ExportedSheet:
    name: str
    headers: list[str]
    rows: list[list[str]]


@dataclass(frozen=True)
class ExportedConfig:
    sheets: list[ExportedSheet]  # in the order of `ConfigTree.all_tables()`; empty when the root is not the config's
    errors: list[ExportError]


def export_config(tree: ConfigTree, data: bytes, file_name: str) -> ExportedConfig:
    """The sheets of the config `data` (the file `file_name`) by the tables of `tree`; a ConfigFileError when it is no XML."""
    if DOCTYPE in data:
        raise ConfigFileError(f"{file_name} has a <!DOCTYPE>, which this tool does not read (it could expand entities)")
    try:
        root = ET.fromstring(data)
    except ET.ParseError as error:
        raise ConfigFileError(f"{file_name} is not well-formed XML: {error}") from error
    errors: list[ExportError] = []
    if root.tag != tree.spec.type:
        errors.append(ExportError(file_name, root.tag, f"the root element is not {tree.spec.type}, the type of config '{tree.spec.file}'"))
        return ExportedConfig([], errors)
    exporter = _Exporter(file_name, errors)
    node = _Node(root, "", (), errors, file_name)
    for table in tree.tables:
        element = node.child(table.spec.field, empty_ok=True, own_check=True)
        if element is not None:
            exporter.read_rows(table, element, None)
    node.leftovers(tree.spec.type)
    sheets = [ExportedSheet(table.sheet, _headers(table), exporter.rows.get(table.sheet, [])) for table in tree.all_tables()]
    return ExportedConfig(sheets, errors)


def _headers(table: Table) -> list[str]:
    leading = [column for column in (table.parent_column, table.key_column) if column is not None]
    return [column.name for column in (*leading, *(column for column in table.columns if not column.unsupported))]


def _join(place: str, part: str) -> str:
    return f"{place}/{part}" if place else part


@dataclass
class _Node:
    """An element being read: what a column or a child table takes of it is marked, what is left over is an error."""

    element: ET.Element
    place: str
    path: tuple[str, ...]  # the nested objects from the row down, for the names of the messages
    errors: list[ExportError]
    file: str
    taken_attributes: set[str] = field(default_factory=set)
    taken_children: set[int] = field(default_factory=set)  # positions among the children
    nested: dict[str, "_Node | None"] = field(default_factory=dict)  # the objects by value taken so far (None: refused), checked with this node

    def fail(self, place: str, message: str) -> None:
        self.errors.append(ExportError(self.file, place, message))

    def attribute(self, name: str) -> str | None:
        self.taken_attributes.add(name)
        return self.element.get(name)

    def attribute_place(self, name: str) -> str:
        return _join(self.place, f"@{name}")

    def has(self, name: str) -> bool:
        """Whether an attribute or an element called `name` is there, without taking it."""
        return name in self.element.attrib or any(child.tag == name for child in self.element)

    def child(self, name: str, empty_ok: bool = False, own_check: bool = False) -> "_Node | None":
        """The only element called `name`, taken; None when there is none, or when it is repeated or empty (an error).

        An object by value is checked for leftovers with this node; a list, a map or a table (`own_check`) is checked by the code that reads its items."""
        if name in self.nested:
            return self.nested[name]
        found = [position for position, child in enumerate(self.element) if child.tag == name]
        self.taken_children.update(found)
        if not found:
            return None
        place = _join(self.place, name)
        node: _Node | None = None
        if len(found) > 1:
            self.fail(place, f"the element '{name}' is there {len(found)} times, a value is given once")
        elif not empty_ok and not self.element[found[0]].attrib and len(self.element[found[0]]) == 0:
            self.fail(place, f"the element '{name}' is empty; the import writes none for an empty value, so it cannot be exported (remove it)")
        else:
            node = _Node(self.element[found[0]], place, () if own_check else (*self.path, name), self.errors, self.file)
        if not own_check:
            self.nested[name] = node
        return node

    def rows(self, name: str, as_rows: bool) -> list["_Node"]:
        """The children called `name` as nodes, taken; a row of a table is named by its field and position (`units[3]`), a list item below its list (`tags/item[2]`)."""
        nodes: list[_Node] = []
        for position, child in enumerate(self.element):
            if child.tag != name:
                continue
            self.taken_children.add(position)
            number = len(nodes) + 1
            place = f"{self.place}[{number}]" if as_rows else _join(self.place, f"{name}[{number}]")
            nodes.append(_Node(child, place, (), self.errors, self.file))
        return nodes

    def leftovers(self, owner: str) -> None:
        """Every attribute and element that nothing took is an error, also inside the nested objects that were taken."""
        for name in self.element.attrib:
            if name not in self.taken_attributes:
                self.fail(self.attribute_place(name), f"not a column of {owner}: {PATH_SEPARATOR.join((*self.path, name))}")
        for position, child in enumerate(self.element):
            if position not in self.taken_children:
                self.fail(_join(self.place, child.tag), f"an element no column or child table of the manifest claims: {PATH_SEPARATOR.join((*self.path, child.tag))}")
        if (self.element.text or "").strip():
            self.fail(self.place, "text inside an element; a config holds attributes and elements only")
        for nested in self.nested.values():
            if nested is not None:
                nested.leftovers(owner)


class _Exporter:
    def __init__(self, file: str, errors: list[ExportError]) -> None:
        self.file = file
        self.errors = errors
        self.rows: dict[str, list[list[str]]] = {}

    def fail(self, place: str, message: str) -> None:
        self.errors.append(ExportError(self.file, place, message))

    def read_rows(self, table: Table, node: _Node, parent_cell: str | None) -> None:
        """The rows of `table` in its list (or map) element `node`, and below them the rows of its child tables."""
        self.rows.setdefault(table.sheet, [])
        for row in node.rows(ENTRY_ELEMENT if table.container == "map" else ITEM_ELEMENT, as_rows=True):
            self._read_row(table, row, parent_cell)
        node.leftovers(f"the rows of {table.spec.field}")

    def _read_row(self, table: Table, row: _Node, parent_cell: str | None) -> None:
        cells: dict[str, str] = {}
        leading: list[str] = [] if parent_cell is None else [parent_cell]
        if table.key_column is not None:
            leading.append(self._key_cell(table.key_column, row))
        for column in table.columns:
            if column.unsupported:
                self._refuse_unsupported(column, row)
            else:
                cells[column.name] = self._cell(column, row)
        values = [*leading, *(cells[column.name] for column in table.columns if not column.unsupported)]
        if not any(values):
            self.fail(row.place, "a row with no value in any column; the import skips such a row")
        self.rows[table.sheet].append(values)
        id_cell = cells[table.id_column.name] if table.id_column is not None else ""
        for child in table.children:
            element = row.child(child.spec.field, own_check=True)
            if element is None:
                continue
            if not id_cell:
                self.fail(row.place, f"the row has no id, so the rows of '{child.spec.field}' cannot name their parent")
            self.read_rows(child, element, id_cell)
        row.leftovers(table.element_type)

    def _key_cell(self, column: Column, row: _Node) -> str:
        text = row.attribute(KEY_ATTRIBUTE)
        if text is None:
            self.fail(row.place, f"the entry has no '{KEY_ATTRIBUTE}' attribute")
            return ""
        return self._scalar_cell(column, text, row.attribute_place(KEY_ATTRIBUTE))

    def _refuse_unsupported(self, column: Column, row: _Node) -> None:
        """Data under a column the import cannot read: it would be lost, so it is an error with the reason."""
        owner: _Node | None = row
        for name in column.path[:-1]:
            owner = owner.child(name, empty_ok=True) if owner is not None else None
        if owner is None or not owner.has(column.path[-1]):
            return
        name = column.path[-1]
        owner.taken_attributes.add(name)
        owner.taken_children.update(position for position, child in enumerate(owner.element) if child.tag == name)
        self.fail(_join(owner.place, name), f"{column.name}: {column.unsupported}")

    def _cell(self, column: Column, row: _Node) -> str:
        owner: _Node | None = row
        for name in column.path[:-1]:
            owner = owner.child(name) if owner is not None else None
        if owner is None:
            return ""
        name = column.path[-1]
        if column.list_of or column.map_of:
            element = owner.child(name, own_check=True)
            return "" if element is None else self._items_cell(column, element)
        text = owner.attribute(name)
        return "" if text is None else self._scalar_cell(column, text, owner.attribute_place(name))

    def _scalar_cell(self, column: Column, text: str, place: str) -> str:
        if not text.strip():
            self.fail(place, "the value is empty, which the import reads as no value; remove the attribute")
            return ""
        if column.kind == "string" and text != text.strip():
            self.fail(place, f"the text has a leading or trailing space, which the import trims: {text!r}")
            return ""
        try:
            cell = parse_cell(column, text)
        except CellError as error:
            self.fail(place, str(error))
            return ""
        assert isinstance(cell, str)
        return self._verified(column, cell, cell, place)

    def _items_cell(self, column: Column, element: _Node) -> str:
        """The cell of a list (`a;b;c`) or of a map (`k=v;k=v`) element."""
        is_map = column.map_of
        pieces: list[str] = []
        for item in element.rows(ENTRY_ELEMENT if is_map else ITEM_ELEMENT, as_rows=False):
            piece = self._item_piece(column, item, is_map)
            item.leftovers("a map entry" if is_map else "a list item")
            if piece is None:
                return ""
            pieces.append(piece)
        element.leftovers(f"the {'map' if is_map else 'list'} {PATH_SEPARATOR.join(element.path)}")
        if not pieces:
            return ""
        try:
            parsed = parse_cell(column, LIST_SEPARATOR.join(pieces))
        except CellError as error:
            self.fail(element.place, str(error))
            return ""
        if isinstance(parsed, MapCell):
            cell = LIST_SEPARATOR.join(f"{key}{MAP_ASSIGN}{value}" for key, value in parsed.entries)
        else:
            assert isinstance(parsed, list)
            cell = LIST_SEPARATOR.join(parsed)
        return self._verified(column, cell, parsed, element.place)

    def _item_piece(self, column: Column, item: _Node, is_map: bool) -> str | None:
        """The text one item takes in the cell, or None (with an error) when the cell cannot hold it as it is."""
        value = item.attribute(VALUE_NAME)
        if value is None:
            self.fail(item.place, f"the item has no '{VALUE_NAME}' attribute")
            return None
        value_place = item.attribute_place(VALUE_NAME)
        key = item.attribute(KEY_ATTRIBUTE) if is_map else None
        if is_map:
            if key is None:
                self.fail(item.place, f"the entry has no '{KEY_ATTRIBUTE}' attribute")
                return None
            if not self._fits("key", key, item.attribute_place(KEY_ATTRIBUTE), column.key_kind == "string", MAP_ASSIGN):
                return None
        if not self._fits("value", value, value_place, column.kind == "string"):
            return None
        return f"{key}{MAP_ASSIGN}{value}" if is_map else value

    def _fits(self, what: str, text: str, place: str, is_string: bool, forbidden: str = "") -> bool:
        """Whether `text` survives being an item of a cell: not empty, with no separator in it, and for a string no space at its ends."""
        if not text.strip():
            self.fail(place, f"the {what} is empty; the import refuses an empty item, so it cannot be written in a cell")
        elif LIST_SEPARATOR in text:
            self.fail(place, f"the {what} {text!r} holds '{LIST_SEPARATOR}', which separates the items of a cell")
        elif forbidden and forbidden in text:
            self.fail(place, f"the {what} {text!r} holds '{forbidden}', which separates a key from its value in a cell")
        elif is_string and text != text.strip():
            self.fail(place, f"the {what} has a leading or trailing space, which the import trims: {text!r}")
        else:
            return True
        return False

    def _verified(self, column: Column, cell: str, expected: object, place: str) -> str:
        """`cell` is what the sheet gets: the import must read it back as `expected`, whatever the spelling rules are."""
        try:
            again = parse_cell(column, cell)
        except CellError as error:
            self.fail(place, f"the cell {cell!r} is not read back by the import: {error}")
            return ""
        if again != expected:
            self.fail(place, f"the cell {cell!r} would not be read back as the same value")
            return ""
        return cell

