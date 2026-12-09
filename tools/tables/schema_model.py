"""The columns of a table, from the schema JSON of a game (`tools/schema/export_schema.py`, version 1).

A table is a list field of the root type whose element is an object. Its columns are the fields of that object, own and inherited (the parent's
first, as the XSD does), a nested object by value flattened into dotted names (`stats.hp`). Only scalars, an optional scalar and a list of scalars
are importable; any other field stays in the set with the reason it is not, so that a sheet naming it gets that reason. This module never knows a
game type: everything comes from the JSON.
"""

from dataclasses import dataclass
from typing import Any

from tables_common import INTEGER_KINDS, PATH_SEPARATOR, SCHEMA_VERSION

SCALAR_KINDS = frozenset({"bool", "float", "double", "string", "enum", *INTEGER_KINDS})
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


def columns_of(schema: Schema, type_name: str, field_name: str) -> list[Column]:
    """The columns of the table `field_name` of `type_name`; a SchemaError when the type or the field is not a table."""
    if type_name not in schema.types:
        raise SchemaError(f"the schema has no type '{type_name}'")
    field = next((f for f in schema.fields_of(type_name) if f["name"] == field_name), None)
    if field is None:
        raise SchemaError(f"type '{type_name}' has no field '{field_name}'")
    desc = field["type"]
    element = desc.get("element") or {}
    if desc.get("kind") != "list" or element.get("kind") != "object":
        found = _describe(desc)
        raise SchemaError(f"field '{type_name}.{field_name}' is {found}, a table needs a list of objects")
    return _object_columns(schema, element["object"], (), 1)


def _object_columns(schema: Schema, type_name: str, prefix: tuple[str, ...], depth: int) -> list[Column]:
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
            columns.extend(_object_columns(schema, desc["object"], path, depth + 1))
        else:
            columns.append(_column(path, desc, attributes))
    return columns


def _column(path: tuple[str, ...], desc: dict[str, Any], attributes: dict[str, Any]) -> Column:
    value_range = tuple(float(bound) for bound in attributes["range"]) if "range" in attributes else None
    required = bool(attributes.get("required", False))
    kind = desc.get("kind", "")
    optional = False
    list_of = False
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
        return Column(path, _describe_inner(kind, optional, list_of), required=required, unsupported=f"kind {_describe_inner(kind, optional, list_of)} is not supported by the import")
    return Column(path, kind, tuple(desc.get("values", ())), value_range, required, list_of, optional)


def _describe_inner(kind: str, optional: bool, list_of: bool) -> str:
    wrapper = "optional" if optional else "list" if list_of else ""
    return f"{wrapper} of {kind}" if wrapper else kind


def _describe(desc: dict[str, Any]) -> str:
    kind = desc.get("kind", "?")
    element = desc.get("element")
    return f"a {kind} of {element.get('kind', '?')}" if element else f"a {kind}"
