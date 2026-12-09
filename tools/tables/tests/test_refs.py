"""References between tables: the id of the target must exist, and the error names the cell, the sheet and the near id."""

import xml.etree.ElementTree as ET

import pytest
from conftest import Workspace, run_import
from tables import main

NOTHING_WRITTEN = "1 error(s), nothing written"


def test_a_reference_is_written_as_the_id_it_holds(roster: Workspace) -> None:
    assert main(roster.import_args()) == 0
    units = {unit.get("id"): unit for unit in ET.parse(roster.roster_xml).getroot().find("units")}
    assert units["u_knight"].get("faction") == "frost"
    assert [item.get("value") for item in units["u_knight"].find("allies")] == ["u_mage", "u_rogue"]


def test_an_empty_reference_cell_is_no_reference(roster: Workspace) -> None:
    assert main(roster.import_args()) == 0
    rogue = next(unit for unit in ET.parse(roster.roster_xml).getroot().find("units") if unit.get("id") == "u_rogue")
    assert rogue.get("faction") is None and rogue.find("allies") is None


def test_an_unknown_id_names_the_cell_the_sheet_and_the_near_id(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.edit_sheet("Units", "Knight,frost", "Knight,frst")
    code, errors = run_import(roster, capsys)
    assert (code, errors) == (1, ["Units!C2 (faction): unknown id 'frst' in Factions (did you mean 'frost'?)", NOTHING_WRITTEN])
    assert not roster.out_dir.exists()


def test_an_unknown_id_far_from_every_id_has_no_suggestion(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.edit_sheet("Units", "Knight,frost", "Knight,zzz")
    assert run_import(roster, capsys)[1][0] == "Units!C2 (faction): unknown id 'zzz' in Factions"


def test_a_bad_item_of_a_list_cell_is_named_by_its_position(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.edit_sheet("Units", "u_mage;u_rogue", "u_mage;u_rouge")
    code, errors = run_import(roster, capsys)
    assert (code, errors[0]) == (1, "Units!D2 (allies): item 2: unknown id 'u_rouge' in Units (did you mean 'u_rogue'?)")


def test_a_table_may_refer_to_itself(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    assert main(roster.import_args()) == 0  # u_knight and u_mage name each other
    roster.edit_sheet("Units", "Mage,ember,u_knight", "Mage,ember,u_wizard")
    assert run_import(roster, capsys)[1][0] == "Units!D3 (allies): item 1: unknown id 'u_wizard' in Units"


def test_a_reference_to_a_sheet_of_another_config_is_checked_too(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    def move_factions(manifest: dict) -> None:
        factions = manifest["configs"][0]["tables"].pop(0)
        manifest["configs"].append({"file": "Factions", "type": "RosterConfig", "tables": [factions]})

    roster.edit_manifest(move_factions)
    assert main(roster.import_args()) == 0
    assert (roster.out_dir / "Factions.xml").exists()
    roster.edit_sheet("Units", "Knight,frost", "Knight,frst")
    assert run_import(roster, capsys)[1][0] == "Units!C2 (faction): unknown id 'frst' in Factions (did you mean 'frost'?)"


def test_a_reference_in_a_grandchild_sheet_names_its_own_sheet(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.edit_sheet("Rewards", "k1,sword", "k1,sord")
    assert run_import(roster, capsys)[1][0] == "Rewards!B2 (item): unknown id 'sord' in Items (did you mean 'sword'?)"


def test_a_reference_to_a_table_whose_own_id_failed_gets_only_the_first_error(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.edit_sheet("Factions", "frost,Frost Clan", ",Frost Clan")
    code, errors = run_import(roster, capsys)
    assert (code, errors) == (1, ["Factions!A2 (id): a value is required", NOTHING_WRITTEN])


def test_a_duplicate_id_does_not_hide_the_references_to_the_ones_that_are_there(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.append_rows("Factions", "frost,Copy\n")
    roster.edit_sheet("Units", "Mage,ember", "Mage,embr")
    code, errors = run_import(roster, capsys)
    assert (code, errors[:2]) == (1, ["Factions!A4 (id): duplicate id 'frost', first used at Factions!A2", "Units!C3 (faction): unknown id 'embr' in Factions (did you mean 'ember'?)"])


def test_a_reference_column_of_another_kind_than_the_target_id_is_exit_2(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    def refer_count_to_items(manifest: dict) -> None:
        manifest["configs"][0]["tables"][2]["children"][0]["children"][0]["refs"]["count"] = "Items"

    roster.edit_manifest(refer_count_to_items)
    code, errors = run_import(roster, capsys)
    assert (code, errors) == (2, ["tables: table 'Rewards': the column 'count' is of kind int32 but the id of 'Items' is of kind string, a reference needs the same kind"])
    assert not roster.out_dir.exists()
