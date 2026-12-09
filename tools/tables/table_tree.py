"""The tables of a manifest against the schema: for every table its element type, columns, id, references and child tables.

A child table is a list or a map of objects inside each row of its parent: its sheet has one more column for the id of the parent row (`parent`) and,
for a map, one for the key (`key`). Both are columns of the sheet and no field of the element, so they are made here as synthetic columns, required,
of the kind of the parent's id and of the map's key. The field a child table claims is no column of its parent. Standard library only.
"""

from collections.abc import Iterator
from dataclasses import dataclass, field

from manifest import ConfigSpec, ManifestError, TableSpec
from schema_model import Column, Schema, SchemaError, columns_of, element_columns, table_shape


@dataclass(eq=False)
class Table:
    spec: TableSpec
    element_type: str
    columns: list[Column]  # what a sheet may hold as a column of the element, without the fields a child table claims
    id_column: Column | None
    container: str = "list"  # "map": the rows are the `<entry>` of a map of objects, `key_column` holds the key
    parent: "Table | None" = None
    parent_column: Column | None = None
    key_column: Column | None = None
    refs: dict[str, "Table"] = field(default_factory=dict)  # the name of a column to the table whose id it holds
    children: list["Table"] = field(default_factory=list)

    @property
    def sheet(self) -> str:
        return self.spec.sheet

    @property
    def sheet_columns(self) -> list[Column]:
        """What a header of the sheet may name: the columns, then the parent's id and the map key of a child table."""
        return [*self.columns, *(column for column in (self.parent_column, self.key_column) if column is not None)]


@dataclass(frozen=True)
class ConfigTree:
    spec: ConfigSpec
    tables: list[Table]

    def all_tables(self) -> list[Table]:
        """Every table of the config, a table before its children, in the order of the manifest."""
        return [table for root in self.tables for table in walk_tables(root)]


def walk_tables(table: Table) -> Iterator[Table]:
    yield table
    for child in table.children:
        yield from walk_tables(child)


def resolve_tables(schema: Schema, configs: list[ConfigSpec]) -> list[ConfigTree]:
    """The trees of all configs with the references between them linked; a ManifestError when the manifest asks what the schema cannot give."""
    trees = []
    for config in configs:
        try:
            tables = [_root_table(schema, config.type, spec) for spec in config.tables]
        except SchemaError as error:
            raise ManifestError(f"config '{config.file}': {error}") from error
        trees.append(ConfigTree(config, tables))
    every_table = [table for tree in trees for table in tree.all_tables()]
    for table in every_table:
        _link_refs(table, {other.sheet: other for other in every_table})
    return trees


def _root_table(schema: Schema, type_name: str, spec: TableSpec) -> Table:
    columns = columns_of(schema, type_name, spec.field)
    element_type = table_shape(schema, type_name, spec.field).element_type
    return _with_children(schema, Table(spec, element_type, columns, _id_column(spec, columns, f"{type_name}.{spec.field}")))


def _with_children(schema: Schema, table: Table) -> Table:
    claimed: set[str] = set()
    for spec in table.spec.children:
        if table.id_column is None:
            raise ManifestError(f"table '{table.sheet}' has the child table '{spec.sheet}' but declares no 'id': a child row names its parent by that id")
        child = _child_table(schema, table, spec)
        claimed.add(spec.field)
        table.children.append(child)
    table.columns = [column for column in table.columns if column.name not in claimed]
    return table


def _child_table(schema: Schema, parent: Table, spec: TableSpec) -> Table:
    try:
        shape = table_shape(schema, parent.element_type, spec.field)
        columns = element_columns(schema, shape.element_type)
    except SchemaError as error:
        raise ManifestError(f"table '{parent.sheet}', child '{spec.sheet}': {error}") from error
    assert parent.id_column is not None
    parent_name = spec.parent or ""
    if shape.container == "list" and spec.key is not None:
        raise ManifestError(f"table '{spec.sheet}': 'key' is for a map, the field '{spec.field}' of {parent.element_type} is a list")
    if shape.container == "map" and spec.key is None:
        raise ManifestError(f"table '{spec.sheet}': the field '{spec.field}' of {parent.element_type} is a map, name the column that holds its key in 'key'")
    names = [column.name for column in columns]
    for header, role in ((parent_name, "parent"), (spec.key, "key")):
        if header is not None and header in names:
            raise ManifestError(f"table '{spec.sheet}': '{role}' is the column '{header}', which is also a field of {shape.element_type}; name another header")
    parent_column = Column((parent_name,), parent.id_column.kind, parent.id_column.values, required=True)
    key_column = Column((spec.key,), shape.key_kind, shape.key_values, required=True) if spec.key is not None else None
    child = Table(spec, shape.element_type, columns, _id_column(spec, columns, f"{parent.element_type}.{spec.field}"), shape.container, parent, parent_column, key_column)
    return _with_children(schema, child)


def _id_column(spec: TableSpec, columns: list[Column], where: str) -> Column | None:
    if spec.id is None:
        return None
    column = next((column for column in columns if column.name == spec.id), None)
    if column is None:
        raise ManifestError(f"table '{spec.sheet}': id '{spec.id}' is not a column of {where}, which has: {', '.join(c.name for c in columns if not c.unsupported)}")
    if column.list_of or column.unsupported or column.map_of:
        raise ManifestError(f"table '{spec.sheet}': id '{spec.id}' must be a scalar column")
    return column


def _link_refs(table: Table, by_sheet: dict[str, Table]) -> None:
    columns = {column.name: column for column in table.columns}
    with_id = [sheet for sheet, other in by_sheet.items() if other.id_column is not None]
    for name, target_sheet in table.spec.refs.items():
        column = columns.get(name)
        if column is None:
            raise ManifestError(f"table '{table.sheet}': 'refs' names '{name}', which is not a column of {table.element_type}, the columns are: {', '.join(columns)}")
        if column.unsupported or column.map_of:
            raise ManifestError(f"table '{table.sheet}': the column '{name}' cannot hold references ({column.unsupported or 'a map'})")
        target = by_sheet.get(target_sheet)
        if target is None or target.id_column is None:
            reason = "is no table of the manifest" if target is None else "declares no 'id'"
            raise ManifestError(f"table '{table.sheet}': the column '{name}' refers to '{target_sheet}', which {reason}; the tables with an id are: {', '.join(with_id)}")
        if (column.kind, column.values) != (target.id_column.kind, target.id_column.values):
            raise ManifestError(
                f"table '{table.sheet}': the column '{name}' is of kind {_kind_text(column)} but the id of '{target_sheet}' is of kind {_kind_text(target.id_column)}, a reference needs the same kind"
            )
        table.refs[name] = target


def _kind_text(column: Column) -> str:
    return f"enum ({', '.join(column.values)})" if column.kind == "enum" else column.kind
