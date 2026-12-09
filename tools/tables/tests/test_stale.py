"""`tables.py check --csv-dir`: a config that is not what its sheets give now is stale, in the sheets' own words when the sheets are wrong."""

import json
import shutil

import pytest
from conftest import FIXTURES, Workspace
from tables import main

EDITED_HEROES = FIXTURES / "edited" / "Heroes.xml"
NEW_ROW = "hero_04,Dara,Mage,5,60,0.1,false,,,,,,\n"


@pytest.fixture
def generated(workspace: Workspace) -> Workspace:
    assert main(workspace.import_args()) == 0
    return workspace


def edit_heroes_sheet(workspace: Workspace) -> None:
    """A changed value (Aria's hp 120 to 150) and a new row, the two edits of the golden `edited/Heroes.xml`."""
    workspace.edit_sheet("Heroes", "Archer,12,120,", "Archer,12,150,")
    workspace.append_rows("Heroes", NEW_ROW)


def stale_check(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> tuple[int, list[str], list[str]]:
    capsys.readouterr()
    code = main(workspace.stale_check_args())
    output = capsys.readouterr()
    return code, output.out.splitlines(), output.err.splitlines()


def test_a_config_made_from_the_sheets_is_current(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    assert stale_check(generated, capsys) == (0, [f"ok {generated.heroes_xml}", "1 generated config(s) are as they were written"], [])


def test_the_roster_config_is_current(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    assert main(roster.import_args()) == 0
    assert stale_check(roster, capsys) == (0, [f"ok {roster.roster_xml}", "1 generated config(s) are as they were written"], [])


def test_a_sheet_changed_without_a_reimport_makes_its_config_stale(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    edit_heroes_sheet(generated)
    code, out, err = stale_check(generated, capsys)
    assert (code, out) == (1, [])
    assert err == [f"{generated.heroes_xml}: stale, the sheets in {generated.csv_dir} give another config; run `tables.py import`"]


def test_the_other_config_of_the_manifest_is_still_current(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    shutil.copy(FIXTURES / "csv" / "Heroes.csv", roster.csv_dir / "Heroes.csv")
    heroes = FIXTURES / "manifest.json"
    roster.edit_manifest(lambda data: data["configs"].extend(json.loads(heroes.read_text(encoding="utf-8"))["configs"]))
    assert main(roster.import_args()) == 0
    edit_heroes_sheet(roster)
    code, out, err = stale_check(roster, capsys)
    assert code == 1
    assert out == [f"ok {roster.roster_xml}"]
    assert [line.split(": ")[0] for line in err] == [str(roster.heroes_xml)]


def test_importing_the_edited_sheets_writes_the_golden_file_and_the_check_passes_again(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    edit_heroes_sheet(generated)
    assert main(generated.import_args()) == 0
    assert generated.heroes_xml.read_bytes() == EDITED_HEROES.read_bytes()
    assert stale_check(generated, capsys)[0] == 0


def test_a_hand_edit_is_reported_as_edited_and_not_as_stale(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    edit_heroes_sheet(generated)
    generated.heroes_xml.write_bytes(generated.heroes_xml.read_bytes().replace(b'hp="120"', b'hp="121"'))
    code, _, err = stale_check(generated, capsys)
    assert (code, len(err)) == (1, 1) and "edited by hand" in err[0]


def test_a_bad_cell_in_the_sheets_is_the_imports_error_with_its_cell(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    generated.edit_sheet("Heroes", "Archer,12,120,", "Archer,12,300,")
    code, out, err = stale_check(generated, capsys)
    assert (code, out) == (1, [])
    assert err[0].startswith("Heroes!E2 (hp): 300 is above the range") and err[-1] == "1 error(s), nothing to compare the configs with"


def test_a_missing_sheet_is_exit_2(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    (generated.csv_dir / "Heroes.csv").unlink()
    code, _, err = stale_check(generated, capsys)
    assert code == 2 and "Heroes" in err[0]


@pytest.mark.parametrize("drop", ["--csv-dir", "--schema"])
def test_the_sheets_and_the_schema_go_together(generated: Workspace, capsys: pytest.CaptureFixture[str], drop: str) -> None:
    args = generated.stale_check_args()
    at = args.index(drop)
    del args[at : at + 2]
    assert main(args) == 2
    assert "error:" in capsys.readouterr().err


def test_without_the_sheets_the_command_is_the_hash_check_only(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    edit_heroes_sheet(generated)
    capsys.readouterr()
    assert main(generated.check_args()) == 0
    assert capsys.readouterr().err == ""
