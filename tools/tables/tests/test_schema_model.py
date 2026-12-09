"""The columns a schema gives a table: order, inheritance, dotted names, and the kinds the import cannot read."""

import pytest
from schema_model import Column, Schema, SchemaError, columns_of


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


@pytest.mark.parametrize(
    ("column", "kind"),
    [
        ("limits", "map"),
        ("choice", "variant"),
        ("span", "pair"),
        ("target", "pointer"),
        ("points", "list of object"),
        ("extra", "opaque"),
        ("amount", "value"),
        ("maybeTags", "optional of list"),
        ("inner.limits", "map"),
    ],
)
def test_an_unsupported_kind_stays_in_the_set_with_its_reason(schema: Schema, column: str, kind: str) -> None:
    found = by_name(columns_of(schema, "OddConfig", "rows"))[column]
    assert found.unsupported == f"kind {kind} is not supported by the import"


def test_a_supported_column_has_no_reason(schema: Schema) -> None:
    assert by_name(columns_of(schema, "OddConfig", "rows"))["ok"].unsupported == ""


@pytest.mark.parametrize(
    ("type_name", "field", "message"),
    [
        ("Nope", "rows", "the schema has no type 'Nope'"),
        ("OddConfig", "nope", "type 'OddConfig' has no field 'nope'"),
        ("OddConfig", "names", "field 'OddConfig.names' is a list of string, a table needs a list of objects"),
        ("OddConfig", "single", "field 'OddConfig.single' is a object, a table needs a list of objects"),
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
