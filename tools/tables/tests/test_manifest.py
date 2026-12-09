"""The manifest of the tables: `refs`, `children`, `parent` and `key`, and every refusal with the text a designer reads."""

import copy
import json
from pathlib import Path

import pytest
from conftest import FIXTURES
from manifest import Manifest, ManifestError, load_manifest, read_manifest, walk_specs
from schema_model import Schema
from table_tree import ConfigTree, resolve_tables

ROSTER = json.loads((FIXTURES / "roster" / "manifest.json").read_text(encoding="utf-8"))
SAME_KIND = "a reference needs the same kind"


def roster() -> dict:
    return copy.deepcopy(ROSTER)


def tables_of(manifest: dict) -> list[dict]:
    return manifest["configs"][0]["tables"]


def units_of(manifest: dict) -> dict:
    return tables_of(manifest)[2]


def levels_of(manifest: dict) -> dict:
    return units_of(manifest)["children"][0]


def perks_of(manifest: dict) -> dict:
    return units_of(manifest)["children"][1]


def rewards_of(manifest: dict) -> dict:
    return levels_of(manifest)["children"][0]


def resolve(schema: Schema, tmp_path: Path, manifest: dict) -> list[ConfigTree]:
    path = tmp_path / "tables.json"
    path.write_text(json.dumps(manifest), encoding="utf-8")
    return resolve_tables(schema, load_manifest(path))


def error_of(schema: Schema, tmp_path: Path, manifest: dict) -> str:
    with pytest.raises(ManifestError) as raised:
        resolve(schema, tmp_path, manifest)
    return str(raised.value)


def test_the_roster_manifest_resolves_to_its_tree(schema: Schema, tmp_path: Path) -> None:
    (tree,) = resolve(schema, tmp_path, roster())
    factions, items, units = tree.tables
    assert [table.sheet for table in tree.all_tables()] == ["Factions", "Items", "Units", "UnitLevels", "Rewards", "Perks"]
    assert [child.sheet for child in units.children] == ["UnitLevels", "Perks"]
    assert {name: target.sheet for name, target in units.refs.items()} == {"faction": "Factions", "allies": "Units"}
    assert units.refs["allies"] is units
    levels, perks = units.children
    assert levels.children[0].refs["item"] is items
    assert (units.element_type, levels.element_type, perks.element_type) == ("Unit", "UnitLevel", "Perk")
    assert (levels.container, perks.container, units.container) == ("list", "map", "list")
    assert factions.refs == {} and factions.children == [] and factions.parent is None


def test_the_fields_a_child_claims_are_no_columns_of_its_parent(schema: Schema, tmp_path: Path) -> None:
    (tree,) = resolve(schema, tmp_path, roster())
    units = tree.tables[2]
    assert [column.name for column in units.columns] == ["id", "name", "faction", "allies", "caps"]
    assert [column.name for column in units.children[0].columns] == ["id", "xp", "hp"]


def test_a_child_has_a_parent_column_of_the_kind_of_its_parents_id_and_a_map_a_key_column(schema: Schema, tmp_path: Path) -> None:
    (tree,) = resolve(schema, tmp_path, roster())
    units = tree.tables[2]
    levels, perks = units.children
    assert (levels.parent_column.name, levels.parent_column.kind, levels.parent_column.required) == ("unit", "string", True)
    assert levels.key_column is None and units.parent_column is None
    assert (perks.key_column.name, perks.key_column.kind, perks.key_column.required) == ("tier", "int32", True)
    assert levels.id_column.name == "id"


def test_a_table_may_refer_to_a_table_of_another_config(schema: Schema, tmp_path: Path) -> None:
    manifest = roster()
    factions = tables_of(manifest).pop(0)
    manifest["configs"].append({"file": "Factions", "type": "RosterConfig", "tables": [factions]})
    trees = resolve(schema, tmp_path, manifest)
    assert trees[0].tables[1].refs["faction"] is trees[1].tables[0]


@pytest.mark.parametrize(
    ("change", "message"),
    [
        (lambda m: tables_of(m)[0].update(parent="x"), "a table of config 'Roster' has an unknown key 'parent', it takes: children, field, gid, id, refs, sheet"),
        (lambda m: tables_of(m)[0].update(key="x"), "a table of config 'Roster' has an unknown key 'key', it takes: children, field, gid, id, refs, sheet"),
        (lambda m: levels_of(m).update(extra=1), "a child table of 'Units' has an unknown key 'extra', it takes: children, field, gid, id, key, parent, refs, sheet"),
        (lambda m: levels_of(m).pop("parent"), "a child table of 'Units' needs a text 'parent'"),
        (lambda m: levels_of(m).update(parent=""), "a child table of 'Units' needs a text 'parent'"),
        (lambda m: levels_of(m).update(key="unit"), "table 'UnitLevels': 'parent' and 'key' name the same column 'unit', they are two columns"),
        (lambda m: levels_of(m).update(key=3), "'key' of the table 'UnitLevels' must be a column name"),
        (lambda m: units_of(m).update(refs=["faction"]), "'refs' of the table 'Units' must be an object of column name to the sheet whose ids it holds"),
        (lambda m: units_of(m)["refs"].update(faction=7), "'refs' of the table 'Units' must be an object of column name to the sheet whose ids it holds"),
        (lambda m: units_of(m).update(children=[]), "'children' of the table 'Units' must be a non-empty list"),
        (lambda m: units_of(m).update(children="x"), "'children' of the table 'Units' must be a non-empty list"),
        (lambda m: units_of(m)["children"].append(dict(levels_of(m), sheet="Other")), "table 'Units' has two children for the field 'levels'"),
        (lambda m: perks_of(m).update(sheet="UnitLevels"), "the sheet 'UnitLevels' is used by two tables of the manifest, a sheet is one table"),
        (lambda m: tables_of(m)[1].update(sheet="Factions"), "the sheet 'Factions' is used by two tables of the manifest, a sheet is one table"),
        (lambda m: m["configs"].append({"file": "Other", "type": "RosterConfig", "tables": [{"field": "items", "sheet": "Items"}]}), "the sheet 'Items' is used by two tables of the manifest, a sheet is one table"),
        (lambda m: m["configs"].append(dict(m["configs"][0])), "the manifest writes the file 'Roster' twice"),
        (lambda m: tables_of(m).append(dict(tables_of(m)[0], sheet="More")), "config 'Roster' has two tables for the field 'factions'"),
    ],
)
def test_a_manifest_that_is_wrong_in_itself_names_the_problem(schema: Schema, tmp_path: Path, change, message: str) -> None:
    manifest = roster()
    change(manifest)
    assert message in error_of(schema, tmp_path, manifest)


def test_every_repeated_file_is_named(schema: Schema, tmp_path: Path) -> None:
    manifest = roster()
    manifest["configs"] += [dict(manifest["configs"][0]), dict(manifest["configs"][0], file="B"), dict(manifest["configs"][0], file="B")]
    assert "the manifest writes the file 'B', 'Roster' twice" in error_of(schema, tmp_path, manifest)


@pytest.mark.parametrize(
    ("change", "message"),
    [
        (lambda m: units_of(m)["refs"].update(nope="Factions"), "table 'Units': 'refs' names 'nope', which is not a column of Unit, the columns are: id, name, faction, allies, caps"),
        (lambda m: units_of(m)["refs"].update(levels="Factions"), "table 'Units': 'refs' names 'levels', which is not a column of Unit, the columns are: id, name, faction, allies, caps"),
        (lambda m: units_of(m)["refs"].update(caps="Factions"), "table 'Units': the column 'caps' cannot hold references (a map)"),
        (lambda m: units_of(m)["refs"].update(faction="Nope"), "table 'Units': the column 'faction' refers to 'Nope', which is no table of the manifest; the tables with an id are: Factions, Items, Units, UnitLevels"),
        (lambda m: units_of(m)["refs"].update(faction="Perks"), "table 'Units': the column 'faction' refers to 'Perks', which declares no 'id'; the tables with an id are: Factions, Items, Units, UnitLevels"),
        (lambda m: rewards_of(m)["refs"].update(count="Items"), f"table 'Rewards': the column 'count' is of kind int32 but the id of 'Items' is of kind string, {SAME_KIND}"),
    ],
)
def test_a_reference_the_schema_cannot_hold_is_refused(schema: Schema, tmp_path: Path, change, message: str) -> None:
    manifest = roster()
    change(manifest)
    assert message in error_of(schema, tmp_path, manifest)


def test_a_reference_to_an_enum_id_names_the_enum(schema: Schema, tmp_path: Path) -> None:
    manifest = {"version": 1, "configs": [{"file": "Heroes", "type": "HeroConfig", "tables": [{"field": "heroes", "sheet": "Heroes", "id": "role", "refs": {"name": "Heroes"}}]}]}
    expected = f"table 'Heroes': the column 'name' is of kind string but the id of 'Heroes' is of kind enum (Warrior, Archer, Mage), {SAME_KIND}"
    assert expected in error_of(schema, tmp_path, manifest)


@pytest.mark.parametrize(
    ("change", "message"),
    [
        (lambda m: units_of(m).pop("id"), "table 'Units' has the child table 'UnitLevels' but declares no 'id': a child row names its parent by that id"),
        (lambda m: levels_of(m).update(field="nope"), "table 'Units', child 'UnitLevels': type 'Unit' has no field 'nope'"),
        (lambda m: levels_of(m).update(field="allies"), "table 'Units', child 'UnitLevels': field 'Unit.allies' is a list of string, a child table needs a list of objects or a map of objects"),
        (lambda m: levels_of(m).update(field="name"), "field 'Unit.name' is a string, a child table needs a list of objects or a map of objects"),
        (lambda m: levels_of(m).update(field="stats.levels"), "'stats.levels' is a path into a nested object, a table or child table field must be a direct field of 'Unit'"),
        (lambda m: levels_of(m).update(key="tier"), "table 'UnitLevels': 'key' is for a map, the field 'levels' of Unit is a list"),
        (lambda m: perks_of(m).pop("key"), "table 'Perks': the field 'perks' of Unit is a map, name the column that holds its key in 'key'"),
        (lambda m: levels_of(m).update(parent="xp"), "table 'UnitLevels': 'parent' is the column 'xp', which is also a field of UnitLevel; name another header"),
        (lambda m: perks_of(m).update(key="power"), "table 'Perks': 'key' is the column 'power', which is also a field of Perk; name another header"),
        (lambda m: levels_of(m).update(id="nope"), "table 'UnitLevels': id 'nope' is not a column of Unit.levels, which has: id, xp, hp"),
        (lambda m: tables_of(m)[0].update(field="nope"), "config 'Roster': type 'RosterConfig' has no field 'nope'"),
    ],
)
def test_a_child_table_the_schema_cannot_hold_is_refused(schema: Schema, tmp_path: Path, change, message: str) -> None:
    manifest = roster()
    change(manifest)
    assert message in error_of(schema, tmp_path, manifest)


def test_a_child_table_of_a_list_of_scalars_is_refused(schema: Schema, tmp_path: Path) -> None:
    manifest = {"version": 1, "configs": [{"file": "Heroes", "type": "HeroConfig", "tables": [
        {"field": "heroes", "sheet": "Heroes", "id": "id", "children": [{"field": "tags", "sheet": "Tags", "parent": "hero"}]}]}]}
    assert "child 'Tags': field 'Hero.tags' is a list of string, a child table needs a list of objects or a map of objects" in error_of(schema, tmp_path, manifest)


def test_a_map_with_a_float_key_is_no_child_table(schema_data: dict, tmp_path: Path) -> None:
    unit = next(t for t in schema_data["types"] if t["name"] == "Unit")
    next(f for f in unit["fields"] if f["name"] == "perks")["type"]["key"] = {"kind": "float"}
    message = error_of(Schema(schema_data), tmp_path, roster())
    assert "field 'Unit.perks' is a map with a float key, a child table needs a string, integer, enum or bool key" in message


def read(tmp_path: Path, manifest: dict) -> Manifest:
    path = tmp_path / "tables.json"
    path.write_text(json.dumps(manifest), encoding="utf-8")
    return read_manifest(path)


def manifest_error(tmp_path: Path, manifest: dict) -> str:
    with pytest.raises(ManifestError) as raised:
        read(tmp_path, manifest)
    return str(raised.value)


def test_a_manifest_without_the_sheets_address_has_none_and_the_same_specs(tmp_path: Path) -> None:
    manifest = read(tmp_path, roster())
    assert manifest.spreadsheet is None
    assert all(table.gid is None for table in walk_specs(manifest.configs[0].tables))
    assert load_manifest(tmp_path / "tables.json") == manifest.configs


def test_the_spreadsheet_and_the_gid_of_a_table_and_a_child_are_read_as_text(tmp_path: Path) -> None:
    manifest = roster()
    manifest["spreadsheet"] = "1aB-c_D9"
    tables_of(manifest)[0]["gid"] = "0"
    units_of(manifest)["gid"] = 12
    levels_of(manifest)["gid"] = "345"
    read_back = read(tmp_path, manifest)
    gids = {table.sheet: table.gid for table in walk_specs(read_back.configs[0].tables)}
    assert read_back.spreadsheet == "1aB-c_D9"
    assert gids == {"Factions": "0", "Items": None, "Units": "12", "UnitLevels": "345", "Rewards": None, "Perks": None}


@pytest.mark.parametrize("spreadsheet", ["", "a b", "a/b", "a?x=1", "id#gid=0", 7, ["x"]])
def test_a_spreadsheet_that_is_no_link_id_is_refused(tmp_path: Path, spreadsheet: object) -> None:
    manifest = roster()
    manifest["spreadsheet"] = spreadsheet
    assert "'spreadsheet' of the manifest must be the id of the spreadsheet's link" in manifest_error(tmp_path, manifest)


@pytest.mark.parametrize("gid", ["", "x1", "-1", "1.5", "0x10", " 3", -1, 1.5, True, ["1"]])
def test_a_gid_that_is_no_tab_number_is_refused(tmp_path: Path, gid: object) -> None:
    manifest = roster()
    levels_of(manifest)["gid"] = gid
    assert f"'gid' of the table 'UnitLevels' must be the number of the tab (digits, as text or a number), not {gid!r}" in manifest_error(tmp_path, manifest)


def test_two_tables_with_one_gid_are_refused_also_as_text_and_number(tmp_path: Path) -> None:
    manifest = roster()
    tables_of(manifest)[0]["gid"] = "5"
    perks_of(manifest)["gid"] = 5
    assert "the gid '5' is used by the tables 'Factions' and 'Perks', a tab is one table" in manifest_error(tmp_path, manifest)


def test_a_manifest_that_names_the_sheets_address_keeps_its_unknown_key_check(tmp_path: Path) -> None:
    manifest = roster()
    manifest["spreadsheets"] = "x"
    assert "the manifest has an unknown key 'spreadsheets', it takes: configs, spreadsheet, version" in manifest_error(tmp_path, manifest)
