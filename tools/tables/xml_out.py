"""The text of a generated config and the header that guards it.

This writes new files only (it never edits one, so the lossless model of tools/migrate is not needed): plain text in the shapes the serializers
write (tools/schema/schema_common.py). A scalar is an attribute, an object by value a child element, a list of scalars `<tags><item value=""/></tags>`;
a map of scalars `<caps><entry key="" value=""/></caps>`, a map of objects `<perks><entry key="" .../></perks>` (the key, then what an item has);
the rows of a table are `<item/>` elements inside the list field of the root, which is named like the root type, and the rows of a child table
the same inside the field of their parent's `<item/>`. The header is the second line, a
comment holding the SHA-256 of every byte after that line, so a hand edit (or an editor's line-end change) shows. Standard library only.
"""

import hashlib
import re
from dataclasses import dataclass, field

from cells import CellValue, MapCell
from schema_model import Column
from tables_common import (
    ENTRY_ELEMENT,
    HEADER_MIDDLE,
    HEADER_PREFIX,
    HEADER_SUFFIX,
    ITEM_ELEMENT,
    KEY_ATTRIBUTE,
    SHA256_HEX_LENGTH,
    VALUE_NAME,
    XML_DECLARATION,
    XML_INDENT,
)

LINE_END = b"\n"
ATTRIBUTE_ESCAPES = {"&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "\t": "&#9;", "\n": "&#10;", "\r": "&#13;"}
HEADER_PATTERN = re.compile(re.escape(HEADER_PREFIX) + r"(.+?)" + re.escape(HEADER_MIDDLE) + f"([0-9a-f]{{{SHA256_HEX_LENGTH}}})" + re.escape(HEADER_SUFFIX))


@dataclass
class Element:
    name: str
    attributes: list[tuple[str, str]] = field(default_factory=list)
    children: list["Element"] = field(default_factory=list)


@dataclass(frozen=True)
class GeneratedHeader:
    sheets: str  # the sheet names as the header lists them
    sha256: str
    body: bytes  # every byte after the header's line


def item_element(values: list[tuple[Column, CellValue]]) -> Element:
    """The `<item>` of one row from its (column, value) pairs in schema order; a nested object is a child element made at its first column."""
    item = Element(ITEM_ELEMENT)
    nested: dict[tuple[str, ...], Element] = {(): item}
    for column, value in values:
        parent = item
        for depth in range(1, len(column.path)):
            prefix = column.path[:depth]
            if prefix not in nested:
                nested[prefix] = Element(prefix[-1])
                parent.children.append(nested[prefix])
            parent = nested[prefix]
        name = column.path[-1]
        if isinstance(value, list):
            parent.children.append(Element(name, children=[Element(ITEM_ELEMENT, [(VALUE_NAME, text)]) for text in value]))
        elif isinstance(value, MapCell):
            parent.children.append(Element(name, children=[Element(ENTRY_ELEMENT, [(KEY_ATTRIBUTE, key), (VALUE_NAME, text)]) for key, text in value.entries]))
        else:
            parent.attributes.append((name, value))
    return item


def entry_element(key: str, values: list[tuple[Column, CellValue]]) -> Element:
    """The `<entry>` of one row of a map of objects: the key attribute, then the attributes and elements the row's other columns make."""
    item = item_element(values)
    return Element(ENTRY_ELEMENT, [(KEY_ATTRIBUTE, key), *item.attributes], item.children)


def append_list(item: Element, field_name: str, rows: list[Element]) -> None:
    """Adds the rows of a child table to the `<item>` of their parent as the element `field_name`, after what the item already holds."""
    item.children.append(Element(field_name, children=rows))


def render_document(root_name: str, sheets: list[str], tables: list[tuple[str, list[Element]]]) -> bytes:
    """The whole file: declaration, header, then the root with one list element per table."""
    root = Element(root_name, children=[Element(field_name, children=rows) for field_name, rows in tables])
    body = "".join(_render(root, 0)).encode("utf-8")
    comment = f"{HEADER_PREFIX}{', '.join(sheets)}{HEADER_MIDDLE}{body_hash(body)}{HEADER_SUFFIX}"
    return f"{XML_DECLARATION}\n{comment}\n".encode() + body


def body_hash(body: bytes) -> str:
    return hashlib.sha256(body).hexdigest()


def read_header(data: bytes) -> GeneratedHeader | None:
    """The generated header of a file's bytes, or None when the file has none (the second line is not the comment this tool writes); a CR before its line end is ignored so that an editor's CRLF reads as an edited body."""
    lines = data.split(LINE_END, 2)
    if len(lines) < 3:
        return None
    try:
        match = HEADER_PATTERN.fullmatch(lines[1].removesuffix(b"\r").decode("utf-8"))
    except UnicodeDecodeError:
        return None
    return GeneratedHeader(match.group(1), match.group(2), lines[2]) if match else None


def _render(element: Element, depth: int) -> list[str]:
    indent = XML_INDENT * depth
    attributes = "".join(f' {name}="{_escape(value)}"' for name, value in element.attributes)
    if not element.children:
        return [f"{indent}<{element.name}{attributes} />\n"]
    lines = [f"{indent}<{element.name}{attributes}>\n"]
    for child in element.children:
        lines.extend(_render(child, depth + 1))
    lines.append(f"{indent}</{element.name}>\n")
    return lines


def _escape(text: str) -> str:
    return "".join(ATTRIBUTE_ESCAPES.get(char, char) for char in text)
