"""The columns a schema gives a table: order, inheritance, dotted names, and the kinds the import cannot read."""

import pytest
from schema_model import Column, Schema, SchemaError, TableShape, columns_of, table_shape


def by_name(columns: list[Column]) -> dict[str, Column]:
    return {column.name: column for column in columns}


def test_columns_follow_the_fields_parent_first_with_the_nested_object_flattened(schema: Schema) -> None:
    names = [column.name for column in columns_of(schema, "HeroConfig", "heroes")]
    assert names == ["id", "name", "role", "level", "hp", "crit", "boss", "tags", "drops", "title", "stats.atk", "stats.def"]


def test_a_column_carries_what_the_field_attributes_say(schema: Schema) -> None:
    columns = by_name(columns_of(schema, "HeroConfig", "heroes"))
    assert columns["id"].required and not columns["name"].required
    assert columns["role"].kind == "enum" and columns["role"].values == ("Warrior", "Archer", "Mage")
    assert columns["hp"].kind == "int32" and columns["hp"].range == (1.0, 200.0)
    assert columns["level"].kind == "uint8" and columns["crit"].range == (0.0, 1.0)
    assert columns["stats.atk"].path == ("stats", "atk")


def test_a_list_of_scalars_is_one_column_that_keeps_the_range_of_its_items(schema: Schema) -> None:
    drops = by_name(columns_of(schema, "HeroConfig", "heroes"))["drops"]
    assert (drops.kind, drops.list_of, drops.range) == ("int32", True, (0.0, 99.0))


def test_an_optional_scalar_is_never_required(schema_data: dict) -> None:
    hero = next(t for t in schema_data["types"] if t["name"] == "Hero")
    title = next(f for f in hero["fields"] if f["name"] == "title")
    title["attributes"] = {"required": True}
    title_column = by_name(columns_of(Schema(schema_data), "HeroConfig", "heroes"))["title"]
    assert title_column.optional and not title_column.required and title_column.kind == "string"


def test_a_child_that_declares_a_field_again_replaces_the_parents_and_takes_its_place(schema_data: dict) -> None:
    hero = next(t for t in schema_data["types"] if t["name"] == "Hero")
    hero["fields"].append({"name": "name", "type": {"kind": "int32"}, "attributes": {}})
    columns = columns_of(Schema(schema_data), "HeroConfig", "heroes")
    assert [column.name for column in columns][0] == "id"
    assert [column.name for column in columns][-3:] == ["stats.atk", "stats.def", "name"]
    assert by_name(columns)["name"].kind == "int32"


NOT_SUPPORTED = "kind {} is not supported by the import"
CHILD_TABLE = "kind {} is a child table, declare it in 'children' of the manifest"


@pytest.mark.parametrize(
    ("column", "reason"),
    [
        ("limits", CHILD_TABLE.format("map of object")),
        ("scores", NOT_SUPPORTED.format("map with a float key") + " (a key that is not a string, integer, enum or bool has no one spelling in a cell)"),
        ("choice", NOT_SUPPORTED.format("variant")),
        ("span", NOT_SUPPORTED.format("pair")),
        ("target", NOT_SUPPORTED.format("pointer")),
        ("points", CHILD_TABLE.format("list of object")),
        ("extra", NOT_SUPPORTED.format("opaque")),
        ("amount", NOT_SUPPORTED.format("value")),
        ("maybeTags", NOT_SUPPORTED.format("optional of list")),
        ("inner.limits", CHILD_TABLE.format("map of object")),
    ],
)
def test_an_unsupported_kind_stays_in_the_set_with_its_reason(schema: Schema, column: str, reason: str) -> None:
    assert by_name(columns_of(schema, "OddConfig", "rows"))[column].unsupported == reason


def with_field(schema_data: dict, type_name: str, field_name: str, desc: dict, attributes: dict | None = None) -> Schema:
    """The schema with one more field on `type_name` (the fixture's types are shared by every test, so a case builds its own)."""
    entry = next(t for t in schema_data["types"] if t["name"] == type_name)
    entry["fields"].append({"name": field_name, "type": desc, "attributes": attributes or {}})
    return Schema(schema_data)


@pytest.mark.parametrize(
    ("desc", "reason"),
    [
        ({"kind": "map", "key": {"kind": "string"}, "element": {"kind": "list", "element": {"kind": "string"}}}, NOT_SUPPORTED.format("map of list")),
        ({"kind": "map", "key": {"kind": "object", "object": "Stats"}, "element": {"kind": "int32"}}, NOT_SUPPORTED.format("map with an object key")),
        ({"kind": "optional", "element": {"kind": "object", "object": "Stats"}}, NOT_SUPPORTED.format("optional of object")),
        ({"kind": "list", "element": {"kind": "list", "element": {"kind": "int32"}}}, NOT_SUPPORTED.format("list of list")),
        ({"kind": "list", "element": {"kind": "pair", "key": {"kind": "int32"}, "element": {"kind": "int32"}}}, NOT_SUPPORTED.format("list of pair")),
    ],
)
def test_the_other_shapes_of_a_container_say_what_they_are(schema_data: dict, desc: dict, reason: str) -> None:
    schema = with_field(schema_data, "Hero", "more", desc)
    assert by_name(columns_of(schema, "HeroConfig", "heroes"))["more"].unsupported.startswith(reason)


def test_a_pair_of_scalars_is_two_columns_with_the_range_and_required_of_the_field(schema_data: dict) -> None:
    schema = with_field(schema_data, "Hero", "span", {"kind": "pair", "key": {"kind": "int32"}, "element": {"kind": "float"}}, {"range": [0.0, 5.0], "required": True})
    columns = columns_of(schema, "HeroConfig", "heroes")
    assert [column.name for column in columns][-2:] == ["span.first", "span.second"]
    first, second = by_name(columns)["span.first"], by_name(columns)["span.second"]
    assert (first.kind, second.kind) == ("int32", "float")
    assert first.range == second.range == (0.0, 5.0)
    assert first.required and second.required and not first.unsupported
    assert first.path == ("span", "first")


def test_the_pair_of_the_roster_item_has_two_columns_in_order(schema: Schema) -> None:
    assert [column.name for column in columns_of(schema, "RosterConfig", "items")] == ["id", "name", "cost.first", "cost.second"]


def test_a_map_of_scalars_is_one_column_that_keeps_the_key_and_the_range_of_its_values(schema: Schema) -> None:
    caps = by_name(columns_of(schema, "RosterConfig", "units"))["caps"]
    assert (caps.map_of, caps.kind, caps.key_kind, caps.range) == (True, "int32", "string", (0.0, 100.0))
    assert not caps.list_of and not caps.optional and not caps.unsupported


@pytest.mark.parametrize("key", [{"kind": "uint8"}, {"kind": "bool"}, {"kind": "enum", "values": ["Warrior", "Mage"]}])
def test_a_map_takes_an_integer_bool_or_enum_key_and_names_its_values(schema_data: dict, key: dict) -> None:
    schema = with_field(schema_data, "Hero", "by", {"kind": "map", "key": key, "element": {"kind": "enum", "values": ["a", "b"]}})
    column = by_name(columns_of(schema, "HeroConfig", "heroes"))["by"]
    assert (column.map_of, column.key_kind, column.key_values, column.kind, column.values) == (True, key["kind"], tuple(key.get("values", ())), "enum", ("a", "b"))


def test_the_columns_of_a_required_nested_object_know_it(schema_data: dict) -> None:
    hero = next(t for t in schema_data["types"] if t["name"] == "Hero")
    stats = next(f for f in hero["fields"] if f["name"] == "stats")
    stats["attributes"] = {"required": True}
    columns = by_name(columns_of(Schema(schema_data), "HeroConfig", "heroes"))
    assert columns["stats.atk"].object_required == columns["stats.def"].object_required == (("stats",),)
    assert columns["hp"].object_required == ()


def test_a_nested_object_that_is_not_required_marks_nothing(schema: Schema) -> None:
    assert all(column.object_required == () for column in columns_of(schema, "HeroConfig", "heroes"))


def test_the_required_objects_of_a_path_are_listed_outermost_first(schema_data: dict) -> None:
    hero = next(t for t in schema_data["types"] if t["name"] == "Hero")
    next(f for f in hero["fields"] if f["name"] == "stats")["attributes"] = {"required": True}
    schema = with_field(schema_data, "Stats", "inner", {"kind": "object", "object": "Nested"}, {"required": True})
    columns = by_name(columns_of(schema, "HeroConfig", "heroes"))
    assert columns["stats.inner.limits"].object_required == (("stats",), ("stats", "inner"))


def test_a_supported_column_has_no_reason(schema: Schema) -> None:
    assert by_name(columns_of(schema, "OddConfig", "rows"))["ok"].unsupported == ""


@pytest.mark.parametrize(
    ("type_name", "field", "message"),
    [
        ("Nope", "rows", "the schema has no type 'Nope'"),
        ("OddConfig", "nope", "type 'OddConfig' has no field 'nope'"),
        ("OddConfig", "names", "field 'OddConfig.names' is a list of string, a table needs a list of objects"),
        ("OddConfig", "single", "field 'OddConfig.single' is an object, a table needs a list of objects"),
    ],
)
def test_a_field_that_is_no_table_is_refused_with_what_it_is(schema: Schema, type_name: str, field: str, message: str) -> None:
    with pytest.raises(SchemaError) as error:
        columns_of(schema, type_name, field)
    assert str(error.value) == message


def test_a_schema_of_another_version_is_refused(schema_data: dict) -> None:
    schema_data["version"] = 2
    with pytest.raises(SchemaError, match="version 2, this tool reads 1"):
        Schema(schema_data)


def test_a_list_of_objects_is_a_child_table_shape(schema: Schema) -> None:
    assert table_shape(schema, "Unit", "levels") == TableShape("list", "UnitLevel")


def test_a_map_of_objects_is_a_child_table_shape_that_names_its_key(schema: Schema) -> None:
    assert table_shape(schema, "Unit", "perks") == TableShape("map", "Perk", "int32")


def test_the_shape_of_a_map_with_an_enum_key_lists_the_names(schema_data: dict) -> None:
    key = {"kind": "enum", "values": ["Warrior", "Mage"]}
    schema = with_field(schema_data, "Unit", "byRole", {"kind": "map", "key": key, "element": {"kind": "object", "object": "Perk"}})
    assert table_shape(schema, "Unit", "byRole") == TableShape("map", "Perk", "enum", ("Warrior", "Mage"))


@pytest.mark.parametrize(
    ("type_name", "field", "message"),
    [
        ("Nope", "levels", "the schema has no type 'Nope'"),
        ("Unit", "nope", "type 'Unit' has no field 'nope'"),
        ("Unit", "allies", "field 'Unit.allies' is a list of string, a child table needs a list of objects or a map of objects"),
        ("Unit", "caps", "field 'Unit.caps' is a map of int32, a child table needs a list of objects or a map of objects"),
        ("Unit", "name", "field 'Unit.name' is a string, a child table needs a list of objects or a map of objects"),
        ("OddConfig", "single", "field 'OddConfig.single' is an object, a child table needs a list of objects or a map of objects"),
        ("Odd", "inner.limits", "'inner.limits' is a path into a nested object, a table or child table field must be a direct field of 'Odd'"),
        ("Odd", "scores", "field 'Odd.scores' is a map of int32, a child table needs a list of objects or a map of objects"),
    ],
)
def test_a_field_that_is_no_child_table_is_refused_with_what_it_is(schema: Schema, type_name: str, field: str, message: str) -> None:
    with pytest.raises(SchemaError) as error:
        table_shape(schema, type_name, field)
    assert str(error.value) == message


def test_a_map_of_objects_with_a_float_key_is_refused(schema: Schema) -> None:
    schema.types["Odd"]["fields"].append({"name": "byFloat", "type": {"kind": "map", "key": {"kind": "float"}, "element": {"kind": "object", "object": "Stats"}}, "attributes": {}})
    with pytest.raises(SchemaError) as error:
        table_shape(schema, "Odd", "byFloat")
    assert str(error.value) == "field 'Odd.byFloat' is a map with a float key, a child table needs a string, integer, enum or bool key"
