"""Child tables: the rows of a list or a map of objects go under the item of their parent, and every way they can go wrong is one error line."""

import xml.etree.ElementTree as ET

import pytest
from conftest import Workspace, run_import
from tables import main

NOTHING_WRITTEN = "error(s), nothing written"


def units_of(workspace: Workspace) -> dict[str, ET.Element]:
    return {unit.get("id"): unit for unit in ET.parse(workspace.roster_xml).getroot().find("units")}


def test_the_rows_are_grouped_under_their_parents_in_the_order_of_the_sheet(roster: Workspace) -> None:
    """The sheet interleaves the levels of two units (knight, rogue, knight, rogue)."""
    assert main(roster.import_args()) == 0
    units = units_of(roster)
    assert [level.get("id") for level in units["u_knight"].find("levels")] == ["k1", "k2"]
    assert [level.get("id") for level in units["u_rogue"].find("levels")] == ["r1", "r2"]
    assert [reward.get("item") for reward in units["u_knight"].find("levels")[0].find("rewards")] == ["sword", "potion"]


def test_a_parent_with_no_rows_has_no_element_for_the_field(roster: Workspace) -> None:
    assert main(roster.import_args()) == 0
    mage = units_of(roster)["u_mage"]
    assert mage.find("levels") is None and mage.find("perks") is None


def test_the_rows_of_a_map_of_objects_are_entries_with_their_key(roster: Workspace) -> None:
    assert main(roster.import_args()) == 0
    assert [(entry.tag, entry.attrib) for entry in units_of(roster)["u_knight"].find("perks")] == [
        ("entry", {"key": "1", "name": "Shield Wall", "power": "3"}),
        ("entry", {"key": "2", "name": "Rally", "power": "4"}),
    ]


def test_an_unknown_parent_id_names_the_cell_and_the_near_id(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.append_rows("UnitLevels", "u_nite,k3,1,1\n")
    code, errors = run_import(roster, capsys)
    assert (code, errors) == (1, ["UnitLevels!A6 (unit): unknown id 'u_nite' in Units (did you mean 'u_knight'?)", f"1 {NOTHING_WRITTEN}"])


def test_an_unknown_parent_id_two_levels_deep_names_the_sheet_of_the_parent(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.append_rows("Rewards", "k9,sword,1\n")
    assert run_import(roster, capsys)[1][0] == "Rewards!A5 (level): unknown id 'k9' in UnitLevels"


def test_an_empty_parent_cell_is_an_error(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.append_rows("UnitLevels", ",k3,1,1\n")
    assert run_import(roster, capsys)[1][0] == "UnitLevels!A6 (unit): a value is required"


def test_a_child_row_of_a_parent_whose_id_failed_is_not_reported_as_orphan(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.edit_sheet("Units", "u_rogue,Rogue", ",Rogue")
    code, errors = run_import(roster, capsys)
    assert (code, errors[0]) == (1, "Units!A4 (id): a value is required")
    assert not any(line.startswith("UnitLevels") or line.startswith("Perks") for line in errors)


def test_a_key_used_twice_under_one_parent_names_the_first_cell(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.append_rows("Perks", "u_knight,1,Copy,1\n")
    code, errors = run_import(roster, capsys)
    assert (code, errors[0]) == (1, "Perks!B5 (tier): duplicate key '1' under unit 'u_knight', first used at Perks!B2")


def test_the_same_key_under_two_parents_is_fine(roster: Workspace) -> None:
    assert main(roster.import_args()) == 0
    units = units_of(roster)
    assert units["u_knight"].find("perks")[0].get("key") == units["u_rogue"].find("perks")[0].get("key") == "1"


def test_the_key_is_checked_as_its_kind(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.edit_sheet("Perks", "u_knight,2", "u_knight,x")
    code, errors = run_import(roster, capsys)
    assert (code, errors[0]) == (1, "Perks!B4 (tier): 'x' is not an integer, expected int32 digits with an optional sign (no decimals, no exponent)")


def test_a_child_sheet_without_its_parent_column_is_an_error_of_the_sheet(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.write_sheet("UnitLevels", "id,xp,hp\nk1,0,100\nk2,50,140\n")
    code, errors = run_import(roster, capsys)
    assert (code, errors) == (1, ["UnitLevels (unit): the sheet has no column for the id of the parent", f"1 {NOTHING_WRITTEN}"])


def test_a_map_sheet_without_its_key_column_is_an_error_of_the_sheet(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.write_sheet("Perks", "unit,name,power\nu_knight,Shield Wall,3\n")
    code, errors = run_import(roster, capsys)
    assert (code, errors) == (1, ["Perks (tier): the sheet has no column for the key of the map", f"1 {NOTHING_WRITTEN}"])


def test_a_repeated_parent_column_is_a_duplicate_column(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.write_sheet("UnitLevels", "id,xp,hp,unit,unit\nk1,0,100,u_knight,u_knight\n")
    assert run_import(roster, capsys)[1][0] == "UnitLevels!E1 (unit): duplicate column, the first is D1"


def test_the_error_limit_counts_across_sheets_and_the_rest_is_said_once(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    roster.append_rows("UnitLevels", "".join(f"nobody,l{number},1,1\n" for number in range(30)))
    roster.append_rows("Perks", "".join(f"u_knight,x,P,{number}\n" for number in range(30)))
    code, errors = run_import(roster, capsys)
    assert code == 1
    assert len(errors) == 52
    assert errors[-2:] == ["... 10 more", f"60 {NOTHING_WRITTEN}"]
    assert sum(line.startswith("...") for line in errors) == 1


def test_nothing_is_written_for_an_error_in_a_child_sheet_and_the_old_file_stays(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    main(roster.import_args())
    before = roster.roster_xml.read_bytes()
    capsys.readouterr()
    roster.edit_sheet("Perks", "Backstab,5", "Backstab,many")
    code, _ = run_import(roster, capsys)
    assert code == 1
    assert roster.roster_xml.read_bytes() == before
    assert [path.name for path in roster.out_dir.iterdir()] == ["Roster.xml"]
