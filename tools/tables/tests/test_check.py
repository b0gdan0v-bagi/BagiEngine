"""`tables.py check`: a generated file is accepted, and a missing, headerless or edited one is reported."""

import json
import shutil

import pytest
from conftest import FIXTURES, Workspace
from tables import main


@pytest.fixture
def generated(workspace: Workspace) -> Workspace:
    assert main(workspace.import_args()) == 0
    return workspace


def check(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> tuple[int, list[str]]:
    code = main(workspace.check_args())
    return code, capsys.readouterr().err.splitlines()


def test_a_fresh_file_passes(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    assert check(generated, capsys) == (0, [])


def test_one_changed_byte_is_a_hand_edit(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    generated.heroes_xml.write_bytes(generated.heroes_xml.read_bytes().replace(b'hp="120"', b'hp="121"'))
    code, errors = check(generated, capsys)
    assert code == 1
    assert errors == [f"{generated.heroes_xml}: edited by hand, its body no longer matches the hash of the header; change the table and import again"]


def test_a_deleted_header_is_reported(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    lines = generated.heroes_xml.read_bytes().split(b"\n")
    generated.heroes_xml.write_bytes(b"\n".join(lines[:1] + lines[2:]))
    code, errors = check(generated, capsys)
    assert (code, errors) == (1, [f"{generated.heroes_xml}: no generated header, the file was not made by tools/tables"])


def test_a_missing_file_is_reported(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    generated.heroes_xml.unlink()
    code, errors = check(generated, capsys)
    assert (code, errors) == (1, [f"{generated.heroes_xml}: the file is missing, run `tables.py import`"])


def test_crlf_line_ends_added_by_an_editor_are_a_hand_edit(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    generated.heroes_xml.write_bytes(generated.heroes_xml.read_bytes().replace(b"\n", b"\r\n"))
    code, errors = check(generated, capsys)
    assert (code, len(errors)) == (1, 1) and "edited by hand" in errors[0]


def test_a_bad_manifest_is_exit_2(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    generated.manifest.write_text("[]", encoding="utf-8")
    code, errors = check(generated, capsys)
    assert code == 2 and "must be a JSON object" in errors[0]


def test_a_good_config_is_printed_with_ok_and_the_count_stays_the_last_line(generated: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    capsys.readouterr()
    assert main(generated.check_args()) == 0
    assert capsys.readouterr().out.splitlines() == [f"ok {generated.heroes_xml}", "1 generated config(s) are as they were written"]


def test_the_roster_set_is_printed_with_ok(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    assert main(roster.import_args()) == 0
    capsys.readouterr()
    assert main(roster.check_args()) == 0
    assert capsys.readouterr().out.splitlines() == [f"ok {roster.roster_xml}", "1 generated config(s) are as they were written"]


def test_an_edited_file_is_a_problem_and_the_other_config_of_the_manifest_is_still_ok(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    shutil.copy(FIXTURES / "csv" / "Heroes.csv", roster.csv_dir / "Heroes.csv")
    heroes = json.loads((FIXTURES / "manifest.json").read_text(encoding="utf-8"))["configs"]
    roster.edit_manifest(lambda data: data["configs"].extend(heroes))
    assert main(roster.import_args()) == 0
    roster.heroes_xml.write_bytes(roster.heroes_xml.read_bytes().replace(b'hp="120"', b'hp="121"'))
    capsys.readouterr()
    assert main(roster.check_args()) == 1
    output = capsys.readouterr()
    assert output.out.splitlines() == [f"ok {roster.roster_xml}"]
    assert [line.split(": ")[0] for line in output.err.splitlines()] == [str(roster.heroes_xml)]
