"""A pair as two dotted columns, a map as one cell, and a required object by value: what each accepts and the exact errors."""

import pytest
from conftest import Workspace, run_import
from tables import main

HEROES_NO_STATS = "id,name\nh1,Aria\n"


def make_stats_required(types: dict[str, dict]) -> None:
    hero = types["Hero"]
    next(field for field in hero["fields"] if field["name"] == "stats")["attributes"] = {"required": True}


def test_the_range_of_a_pair_applies_to_both_columns(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.edit_sheet("Items", "sword,Iron Sword,10,0", "sword,Iron Sword,10000,-1")
    code, errors = run_import(roster, capsys)
    assert code == 1
    assert errors[:2] == ["Items!C2 (cost.first): 10000 is above the range [0, 9999]", "Items!D2 (cost.second): -1 is below the range [0, 9999]"]


def test_a_pair_is_two_attributes_of_one_element(roster: Workspace) -> None:
    assert main(roster.import_args()) == 0
    assert '<cost first="5" second="3" />' in roster.roster_xml.read_text(encoding="utf-8")


def test_a_required_pair_needs_both_cells(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.edit_schema(lambda types: next(f for f in types["Item"]["fields"] if f["name"] == "cost")["attributes"].update(required=True))
    roster.edit_sheet("Items", "potion,\"Potion, red\",5,3", "potion,\"Potion, red\",5,")
    code, errors = run_import(roster, capsys)
    assert (code, errors[0]) == (1, "Items!D3 (cost.second): a value is required")


@pytest.mark.parametrize(
    ("cell", "message"),
    [
        ("hp=100;mp", "item 2: 'mp' needs key=value"),
        ("hp=101", "item 1: value: 101 is above the range [0, 100]"),
        ("hp=1;hp=2", "item 2: duplicate key 'hp', first at item 1"),
        ("hp=1;;mp=2", "item 2 is empty (items are separated by ';', no empty item and no trailing ';')"),
        ("=1", "item 1: the key is empty, write key=value"),
        ("hp=x", "item 1: value: 'x' is not an integer, expected int32 digits with an optional sign (no decimals, no exponent)"),
        ("hp=", "item 1: the value of 'hp' is empty, write key=value"),
    ],
)
def test_a_map_cell_error_names_the_cell_and_the_item(roster: Workspace, capsys: pytest.CaptureFixture[str], cell: str, message: str) -> None:
    roster.edit_sheet("Units", "hp=100;mp=20", cell)
    code, errors = run_import(roster, capsys)
    assert (code, errors[0]) == (1, f"Units!E2 (caps): {message}")


def test_a_map_cell_is_written_as_entries_in_the_order_of_the_cell(roster: Workspace) -> None:
    roster.edit_sheet("Units", "hp=100;mp=20", "mp=20;hp=100")
    assert main(roster.import_args()) == 0
    text = roster.roster_xml.read_text(encoding="utf-8")
    assert text.index('<entry key="mp" value="20" />') < text.index('<entry key="hp" value="100" />')


def test_a_required_object_with_every_column_empty_is_an_error_at_its_first_column(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.edit_schema(make_stats_required)
    workspace.write_sheet("Heroes", "id,stats.atk,stats.def\nh1,,\n")
    code, errors = run_import(workspace, capsys)
    assert (code, errors) == (1, ["Heroes!B2 (stats.atk): the object 'stats' is required, fill at least one of its columns: stats.atk, stats.def", "1 error(s), nothing written"])


def test_a_required_object_with_one_column_filled_is_fine(workspace: Workspace) -> None:
    workspace.edit_schema(make_stats_required)
    workspace.write_sheet("Heroes", "id,stats.atk,stats.def\nh1,,5\n")
    assert main(workspace.import_args()) == 0
    assert '<stats def="5" />' in workspace.heroes_xml.read_text(encoding="utf-8")


def test_a_required_object_the_sheet_has_no_column_for_is_an_error_of_the_sheet(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.edit_schema(make_stats_required)
    workspace.write_sheet("Heroes", HEROES_NO_STATS)
    code, errors = run_import(workspace, capsys)
    assert (code, errors[0]) == (1, "Heroes (stats): the object 'stats' is required, the sheet has none of them: stats.atk, stats.def")


def test_a_required_column_of_a_required_object_reports_its_own_cell_only(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    def require_both(types: dict[str, dict]) -> None:
        make_stats_required(types)
        next(field for field in types["Stats"]["fields"] if field["name"] == "atk")["attributes"] = {"required": True}

    workspace.edit_schema(require_both)
    workspace.write_sheet("Heroes", "id,stats.atk,stats.def\nh1,,\n")
    code, errors = run_import(workspace, capsys)
    assert (code, errors) == (1, ["Heroes!B2 (stats.atk): a value is required", "1 error(s), nothing written"])


def test_an_object_that_is_not_required_may_be_empty(workspace: Workspace) -> None:
    workspace.write_sheet("Heroes", "id,stats.atk,stats.def\nh1,,\n")
    assert main(workspace.import_args()) == 0
    assert "<stats" not in workspace.heroes_xml.read_text(encoding="utf-8")
