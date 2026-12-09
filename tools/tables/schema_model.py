"""The columns of a table, from the schema JSON of a game (`tools/schema/export_schema.py`, version 1).

A table is a list field of the root type whose element is an object. Its columns are the fields of that object, own and inherited (the parent's
first, as the XSD does), a nested object by value flattened into dotted names (`stats.hp`), a pair of scalars as two (`cost.first`, `cost.second`).
Importable in a cell: a scalar, an optional scalar, a list of scalars and a map of scalars (a string, integer, enum or bool key). A list or a map of
objects is no column but a child table (`table_shape` says what a field is); any other field stays in the set with the reason it is not importable,
so that a sheet naming it gets that reason. This module never knows a game type: everything comes from the JSON.
"""

from dataclasses import dataclass, replace
from typing import Any

from tables_common import INTEGER_KINDS, PAIR_FIRST, PAIR_SECOND, PATH_SEPARATOR, SCHEMA_VERSION

SCALAR_KINDS = frozenset({"bool", "float", "double", "string", "enum", *INTEGER_KINDS})
KEY_KINDS = SCALAR_KINDS - {"float", "double"}  # a float key has several spellings (`1`, `1.0`), so two cells could mean one key
CHILD_TABLE_HINT = "is a child table, declare it in 'children' of the manifest"
MAX_OBJECT_DEPTH = 8  # an object by value cannot hold itself; this only stops a malformed schema


class SchemaError(Exception):
    """The schema, or what the manifest asks of it, cannot be used; the message says why."""


@dataclass(frozen=True)
class Column:
    """One column of a table."""

    path: tuple[str, ...]  # the fields from the element down: ("stats", "hp")
    kind: str  # the scalar kind, or what the unsupported field is (`map`, `list of object`, ...)
    values: tuple[str, ...] = ()  # the names of an enum
    range: tuple[float, float] | None = None  # inclusive, from the field's `range`
    required: bool = False
    list_of: bool = False  # the cell holds items separated by LIST_SEPARATOR
    optional: bool = False
    unsupported: str = ""  # why the import cannot read this column; empty when it can
    map_of: bool = False  # the cell holds `key=value` items separated by LIST_SEPARATOR; `kind`, `values` and `range` are the value's
    key_kind: str = ""  # the kind of the key of a map cell
    key_values: tuple[str, ...] = ()  # the names of an enum key
    object_required: tuple[tuple[str, ...], ...] = ()  # the paths of the `required` nested objects this column sits in, outermost first

    @property
    def name(self) -> str:
        return PATH_SEPARATOR.join(self.path)


class Schema:
    """The types of a schema JSON by name."""

    def __init__(self, data: dict[str, Any]) -> None:
        if not isinstance(data, dict) or data.get("version") != SCHEMA_VERSION:
            version = data.get("version") if isinstance(data, dict) else None
            raise SchemaError(f"the schema has version {version!r}, this tool reads {SCHEMA_VERSION}")
        self.types: dict[str, dict[str, Any]] = {entry["name"]: entry for entry in data.get("types", [])}

    def fields_of(self, type_name: str) -> list[dict[str, Any]]:
        """The fields of a type, the parent's first; a field a child declares again replaces the parent's and moves to the child's place."""
        chain: list[dict[str, Any]] = []
        current: dict[str, Any] | None = self.types.get(type_name)
        while current is not None:
            chain.append(current)
            parent = current.get("parent")
            current = self.types.get(parent) if parent else None
        fields: dict[str, dict[str, Any]] = {}
        for entry in reversed(chain):
            for field in entry.get("fields", []):
                fields.pop(field["name"], None)
                fields[field["name"]] = field
        return list(fields.values())


@dataclass(frozen=True)
class TableShape:
    """What a field is when it holds the rows of a child table."""

    container: str  # "list" or "map"
    element_type: str  # the object type of a row
    key_kind: str = ""  # a map: the kind of its key
    key_values: tuple[str, ...] = ()  # a map with an enum key: its names


def columns_of(schema: Schema, type_name: str, field_name: str) -> list[Column]:
    """The columns of the table `field_name` of `type_name`; a SchemaError when the type or the field is not a table."""
    field = _field_of(schema, type_name, field_name)
    desc = field["type"]
    element = desc.get("element") or {}
    if desc.get("kind") != "list" or element.get("kind") != "object":
        raise SchemaError(f"field '{type_name}.{field_name}' is {_describe(desc)}, a table needs a list of objects")
    return element_columns(schema, element["object"])


def element_columns(schema: Schema, element_type: str) -> list[Column]:
    """The columns of the rows of type `element_type`: a table's, or a child table's (`table_shape` gives its type)."""
    return _object_columns(schema, element_type, (), 1, ())


def table_shape(schema: Schema, type_name: str, field_name: str) -> TableShape:
    """What the direct field `field_name` of `type_name` holds as a child table: a list of objects, or a map of objects by a scalar key."""
    field = _field_of(schema, type_name, field_name)
    desc = field["type"]
    kind = desc.get("kind")
    element = desc.get("element") or {}
    if kind not in ("list", "map") or element.get("kind") != "object":
        raise SchemaError(f"field '{type_name}.{field_name}' is {_describe(desc)}, a child table needs a list of objects or a map of objects")
    if element["object"] not in schema.types:
        raise SchemaError(f"the schema has no type '{element['object']}'")
    if kind == "list":
        return TableShape("list", element["object"])
    key = desc.get("key") or {}
    if key.get("kind") not in KEY_KINDS:
        raise SchemaError(f"field '{type_name}.{field_name}' is a map with {_describe_key(key)}, a child table needs a string, integer, enum or bool key")
    return TableShape("map", element["object"], key["kind"], tuple(key.get("values", ())))


def _field_of(schema: Schema, type_name: str, field_name: str) -> dict[str, Any]:
    if type_name not in schema.types:
        raise SchemaError(f"the schema has no type '{type_name}'")
    field = next((f for f in schema.fields_of(type_name) if f["name"] == field_name), None)
    if field is None and PATH_SEPARATOR in field_name:
        raise SchemaError(f"'{field_name}' is a path into a nested object, a table or child table field must be a direct field of '{type_name}'")
    if field is None:
        raise SchemaError(f"type '{type_name}' has no field '{field_name}'")
    return field


def _object_columns(schema: Schema, type_name: str, prefix: tuple[str, ...], depth: int, required_objects: tuple[tuple[str, ...], ...]) -> list[Column]:
    if type_name not in schema.types:
        raise SchemaError(f"the schema has no type '{type_name}'")
    if depth > MAX_OBJECT_DEPTH:
        raise SchemaError(f"type '{type_name}' nests objects by value more than {MAX_OBJECT_DEPTH} deep")
    columns: list[Column] = []
    for field in schema.fields_of(type_name):
        path = (*prefix, field["name"])
        attributes = field.get("attributes", {})
        desc = field["type"]
        if desc.get("kind") == "object" and desc.get("object") in schema.types:
            inner = (*required_objects, path) if attributes.get("required", False) else required_objects
            columns.extend(_object_columns(schema, desc["object"], path, depth + 1, inner))
        elif desc.get("kind") == "pair" and _is_scalar(desc.get("key")) and _is_scalar(desc.get("element")):
            columns.append(replace(_column((*path, PAIR_FIRST), desc["key"], attributes), object_required=required_objects))
            columns.append(replace(_column((*path, PAIR_SECOND), desc["element"], attributes), object_required=required_objects))
        else:
            columns.append(replace(_column(path, desc, attributes), object_required=required_objects))
    return columns


def _is_scalar(desc: dict[str, Any] | None) -> bool:
    return (desc or {}).get("kind") in SCALAR_KINDS


def _column(path: tuple[str, ...], desc: dict[str, Any], attributes: dict[str, Any]) -> Column:
    value_range = tuple(float(bound) for bound in attributes["range"]) if "range" in attributes else None
    required = bool(attributes.get("required", False))
    kind = desc.get("kind", "")
    optional = False
    list_of = False
    if kind == "map":
        return _map_column(path, desc, value_range, required)
    if kind == "optional":
        optional = True
        required = False  # an absent value is what an optional is for
        desc = desc.get("element") or {}
        kind = desc.get("kind", "")
    elif kind == "list":
        list_of = True
        desc = desc.get("element") or {}
        kind = desc.get("kind", "")
    if kind not in SCALAR_KINDS:
        found = _describe_inner(kind, optional, list_of)
        # only a list of objects is a child table; an optional object stays unsupported
        reason = f"kind {found} {CHILD_TABLE_HINT}" if list_of and kind == "object" else f"kind {found} is not supported by the import"
        return Column(path, found, required=required, unsupported=reason)
    return Column(path, kind, tuple(desc.get("values", ())), value_range, required, list_of, optional)


def _map_column(path: tuple[str, ...], desc: dict[str, Any], value_range: tuple[float, ...] | None, required: bool) -> Column:
    key = desc.get("key") or {}
    value = desc.get("element") or {}
    if value.get("kind") == "object" and key.get("kind") in KEY_KINDS:
        return Column(path, "map of object", required=required, unsupported=f"kind map of object {CHILD_TABLE_HINT}")
    if key.get("kind") not in KEY_KINDS:
        found = f"map with {_describe_key(key)}"
        return Column(path, found, required=required, unsupported=f"kind {found} is not supported by the import (a key that is not a string, integer, enum or bool has no one spelling in a cell)")
    if value.get("kind") not in SCALAR_KINDS:
        found = f"map of {value.get('kind', '?')}"
        return Column(path, found, required=required, unsupported=f"kind {found} is not supported by the import")
    return Column(path, value["kind"], tuple(value.get("values", ())), value_range, required, map_of=True, key_kind=key["kind"], key_values=tuple(key.get("values", ())))


def _describe_inner(kind: str, optional: bool, list_of: bool) -> str:
    wrapper = "optional" if optional else "list" if list_of else ""
    return f"{wrapper} of {kind}" if wrapper else kind


def _describe(desc: dict[str, Any]) -> str:
    kind = desc.get("kind", "?")
    element = desc.get("element")
    return _with_article(f"{kind} of {element.get('kind', '?')}" if element else kind)


def _describe_key(key: dict[str, Any]) -> str:
    return _with_article(f"{key.get('kind', '?')} key")


def _with_article(text: str) -> str:
    return f"{'an' if text[0] in 'aeiou' else 'a'} {text}"
