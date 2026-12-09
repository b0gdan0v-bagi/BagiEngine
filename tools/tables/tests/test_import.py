"""`tables.py import`: the golden file, and every kind of error with the exact text a designer reads."""

import json
from pathlib import Path

import pytest
from conftest import FIXTURES, Workspace
from tables import main

HEADER = "id,name,role,level,hp,crit,boss,tags,drops,title,stats.atk,stats.def\n"
GOOD_ROW = "h1,Aria,Archer,12,120,0.25,true,a;b,1;2,,15,7\n"


def run(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> tuple[int, list[str]]:
    code = main(workspace.import_args())
    return code, capsys.readouterr().err.splitlines()


def test_the_csv_becomes_the_golden_file_byte_for_byte(workspace: Workspace) -> None:
    assert main(workspace.import_args()) == 0
    assert workspace.heroes_xml.read_bytes() == (FIXTURES / "expected" / "Heroes.xml").read_bytes()


def test_a_second_import_writes_the_same_bytes(workspace: Workspace) -> None:
    main(workspace.import_args())
    first = workspace.heroes_xml.read_bytes()
    assert main(workspace.import_args()) == 0
    assert workspace.heroes_xml.read_bytes() == first


def test_the_roster_set_becomes_its_golden_file_byte_for_byte(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    assert main(roster.import_args()) == 0
    assert roster.roster_xml.read_bytes() == (FIXTURES / "roster" / "expected" / "Roster.xml").read_bytes()
    assert capsys.readouterr().out.splitlines() == [f"wrote {roster.roster_xml}"]


def test_the_check_passes_on_what_the_roster_import_wrote(roster: Workspace) -> None:
    main(roster.import_args())
    assert main(roster.check_args()) == 0


def test_a_second_roster_import_writes_the_same_bytes(roster: Workspace) -> None:
    main(roster.import_args())
    first = roster.roster_xml.read_bytes()
    assert main(roster.import_args()) == 0
    assert roster.roster_xml.read_bytes() == first


@pytest.mark.parametrize(("line_end", "bom"), [("\n", ""), ("\r\n", "\ufeff"), ("\n", "\ufeff")])
def test_line_ends_and_a_bom_of_the_sheet_do_not_change_the_file(workspace: Workspace, line_end: str, bom: str) -> None:
    """Git may normalize the fixture's own line ends, so each form is written here."""
    text = (FIXTURES / "csv" / "Heroes.csv").read_bytes().decode("utf-8-sig").replace("\r\n", "\n").replace("\n", line_end)
    workspace.write_sheet("Heroes", bom + text)
    assert main(workspace.import_args()) == 0
    assert workspace.heroes_xml.read_bytes() == (FIXTURES / "expected" / "Heroes.xml").read_bytes()


def test_an_unknown_column_names_its_header_cell_and_the_near_one(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.write_sheet("Heroes", "id,name,hpp\nh1,Aria,5\n")
    code, errors = run(workspace, capsys)
    assert code == 1
    assert errors[0] == "Heroes!C1 (hpp): unknown column (did you mean 'hp'?)"
    assert not workspace.out_dir.exists()


def test_a_required_field_with_an_empty_cell_names_the_cell(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.write_sheet("Heroes", HEADER + GOOD_ROW + ",Nameless,Mage,1,1,0,false,,,,,\n")
    code, errors = run(workspace, capsys)
    assert (code, errors[0]) == (1, "Heroes!A3 (id): a value is required")


def test_a_required_field_without_a_column_is_an_error_of_the_sheet(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.write_sheet("Heroes", "name\nAria\n")
    code, errors = run(workspace, capsys)
    assert (code, errors[0]) == (1, "Heroes (id): the sheet has no column for this required field")


def test_an_id_column_the_sheet_lacks_is_an_error_of_the_sheet(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    manifest = json.loads(workspace.manifest.read_text(encoding="utf-8"))
    manifest["configs"][0]["tables"][0]["id"] = "name"
    workspace.write_manifest(manifest)
    workspace.write_sheet("Heroes", "id,hp\nh1,1\n")
    code, errors = run(workspace, capsys)
    assert (code, errors[0]) == (1, "Heroes (name): the sheet has no column for the id")


def test_a_wrong_type_names_the_cell_and_what_was_expected(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.write_sheet("Heroes", HEADER + "h1,Aria,Archer,12.5,120,0,true,,,,,\n")
    code, errors = run(workspace, capsys)
    assert (code, errors[0]) == (1, "Heroes!D2 (level): '12.5' is not an integer, expected uint8 digits with an optional sign (no decimals, no exponent)")


def test_a_value_out_of_range_says_the_range_and_the_dotted_column_is_named(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.write_sheet("Heroes", HEADER + "h1,Aria,Archer,12,300,0,true,,,,,\nh2,Bo,Mage,1,1,0,true,,1;100,,,\n")
    code, errors = run(workspace, capsys)
    assert code == 1
    assert errors[:2] == ["Heroes!E2 (hp): 300 is above the range [1, 200]", "Heroes!I3 (drops): item 2: 100 is above the range [0, 99]"]


def test_a_duplicate_id_names_the_first_cell(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.write_sheet("Heroes", HEADER + GOOD_ROW + GOOD_ROW.replace("Aria", "Copy"))
    code, errors = run(workspace, capsys)
    assert (code, errors[0]) == (1, "Heroes!A3 (id): duplicate id 'h1', first used at Heroes!A2")


def test_a_kind_the_import_does_not_know_is_named_at_the_header(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    manifest = json.loads(workspace.manifest.read_text(encoding="utf-8"))
    manifest["configs"][0] = {"file": "Odd", "type": "OddConfig", "tables": [{"field": "rows", "sheet": "Odd"}]}
    workspace.write_manifest(manifest)
    workspace.write_sheet("Odd", "ok,limits,inner.limits\nx,1,2\n")
    code, errors = run(workspace, capsys)
    assert code == 1
    assert errors[:2] == [
        "Odd!B1 (limits): kind map of object is a child table, declare it in 'children' of the manifest",
        "Odd!C1 (inner.limits): kind map of object is a child table, declare it in 'children' of the manifest",
    ]


def test_a_value_below_a_missing_header_is_an_error(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.write_sheet("Heroes", "id\nh1,stray\n")
    code, errors = run(workspace, capsys)
    assert (code, errors[0]) == (1, "Heroes!B2: a value in a column that has no header")


def test_a_repeated_header_is_an_error(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.write_sheet("Heroes", "id,hp,hp\nh1,1,2\n")
    code, errors = run(workspace, capsys)
    assert (code, errors[0]) == (1, "Heroes!C1 (hp): duplicate column, the first is B1")


def test_every_error_of_a_run_is_listed_and_nothing_is_written(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.write_sheet("Heroes", HEADER + "h1,A,Nope,0,300,2,maybe,,,,x,\n")
    code, errors = run(workspace, capsys)
    assert code == 1
    assert [line.split(":")[0] for line in errors[:-1]] == ["Heroes!C2 (role)", "Heroes!D2 (level)", "Heroes!E2 (hp)", "Heroes!F2 (crit)", "Heroes!G2 (boss)", "Heroes!K2 (stats.atk)"]
    assert errors[-1] == "6 error(s), nothing written"
    assert not workspace.out_dir.exists()


def test_the_list_stops_at_the_cap_and_counts_the_rest(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.write_sheet("Heroes", HEADER + "".join(f"h{n},A,Mage,0,1,0,true,,,,,\n" for n in range(60)))
    code, errors = run(workspace, capsys)
    assert code == 1
    assert len(errors) == 52 and errors[-2:] == ["... 10 more", "60 error(s), nothing written"]


def test_an_old_file_stays_when_the_new_import_fails(workspace: Workspace) -> None:
    main(workspace.import_args())
    before = workspace.heroes_xml.read_bytes()
    workspace.write_sheet("Heroes", HEADER + "h1,A,Nope,1,1,0,true,,,,,\n")
    assert main(workspace.import_args()) == 1
    assert workspace.heroes_xml.read_bytes() == before
    assert [path.name for path in workspace.out_dir.iterdir()] == ["Heroes.xml"]


def test_a_second_config_of_the_manifest_is_written_too(workspace: Workspace) -> None:
    manifest = json.loads(workspace.manifest.read_text(encoding="utf-8"))
    manifest["configs"].append({"file": "Boss", "type": "HeroConfig", "tables": [{"field": "heroes", "sheet": "Boss", "id": "id"}]})
    workspace.write_manifest(manifest)
    workspace.write_sheet("Boss", "id,name\nb1,Big\n")
    assert main(workspace.import_args()) == 0
    boss = (workspace.out_dir / "Boss.xml").read_text(encoding="utf-8")
    assert "from the sheets: Boss." in boss and '<item id="b1" name="Big" />' in boss
    assert workspace.heroes_xml.exists()


def test_a_failure_while_writing_the_second_config_leaves_the_first_as_it_was(workspace: Workspace, monkeypatch: pytest.MonkeyPatch) -> None:
    manifest = json.loads(workspace.manifest.read_text(encoding="utf-8"))
    manifest["configs"].append({"file": "Boss", "type": "HeroConfig", "tables": [{"field": "heroes", "sheet": "Boss", "id": "id"}]})
    workspace.write_manifest(manifest)
    workspace.write_sheet("Boss", "id,name\nb1,Big\n")
    main(workspace.import_args())
    before = workspace.heroes_xml.read_bytes()
    workspace.write_sheet("Heroes", HEADER + GOOD_ROW)
    real_write = Path.write_bytes
    writes: list[Path] = []

    def failing_write(path: Path, data: bytes) -> int:
        writes.append(path)
        if len(writes) == 2:
            raise OSError("disk full")
        return real_write(path, data)

    monkeypatch.setattr(Path, "write_bytes", failing_write)
    with pytest.raises(OSError):
        main(workspace.import_args())
    assert workspace.heroes_xml.read_bytes() == before
    assert sorted(path.name for path in workspace.out_dir.iterdir()) == ["Boss.xml", "Heroes.xml"]


def test_strings_are_escaped_for_an_attribute(workspace: Workspace) -> None:
    workspace.write_sheet("Heroes", 'id,name\nh1,"a&b ""q"" <x>\nnext\ttab"\n')
    assert main(workspace.import_args()) == 0
    assert 'name="a&amp;b &quot;q&quot; &lt;x&gt;&#10;next&#9;tab"' in workspace.heroes_xml.read_text(encoding="utf-8")


def test_a_cell_with_a_newline_is_one_row(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.write_sheet("Heroes", 'id,name,hp\nh1,"two\nlines",1\nh2,B,999\n')
    code, errors = run(workspace, capsys)
    assert (code, errors[0]) == (1, "Heroes!C3 (hp): 999 is above the range [1, 200]")


@pytest.mark.parametrize(
    ("change", "message"),
    [
        (lambda m: m.update(version=2), "the manifest has version 2, this tool reads 1"),
        (lambda m: m["configs"][0].update(type="Nope"), "config 'Heroes': the schema has no type 'Nope'"),
        (lambda m: m["configs"][0]["tables"][0].update(field="nope"), "config 'Heroes': type 'HeroConfig' has no field 'nope'"),
        (lambda m: m["configs"][0]["tables"][0].update(id="nope"), "table 'Heroes': id 'nope' is not a column of HeroConfig.heroes, which has: id, name, role,"),
        (lambda m: m["configs"][0]["tables"][0].update(sheet="Missing"), "cannot read"),
        (lambda m: m["configs"][0]["tables"][0].update(idd="id"), "a table of config 'Heroes' has an unknown key 'idd', it takes: children, field, gid, id, refs, sheet"),
        (lambda m: m["configs"][0].update(file="../Heroes"), "config file '../Heroes' must be a name without a folder"),
        (lambda m: m["configs"].append(dict(m["configs"][0])), "the manifest writes the file 'Heroes' twice"),
    ],
)
def test_a_bad_manifest_is_exit_2_and_names_the_problem(workspace: Workspace, capsys: pytest.CaptureFixture[str], change, message: str) -> None:
    manifest = json.loads(workspace.manifest.read_text(encoding="utf-8"))
    change(manifest)
    workspace.write_manifest(manifest)
    code, errors = run(workspace, capsys)
    assert code == 2
    assert message in errors[0]
    assert not workspace.out_dir.exists()


def test_a_field_that_is_no_table_is_exit_2(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    manifest = json.loads(workspace.manifest.read_text(encoding="utf-8"))
    manifest["configs"][0] = {"file": "Odd", "type": "OddConfig", "tables": [{"field": "names", "sheet": "Heroes"}]}
    workspace.write_manifest(manifest)
    code, errors = run(workspace, capsys)
    assert (code, errors[0]) == (2, "tables: config 'Odd': field 'OddConfig.names' is a list of string, a table needs a list of objects")


def test_a_schema_that_is_not_json_is_exit_2(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.schema.write_text("{", encoding="utf-8")
    code, errors = run(workspace, capsys)
    assert code == 2 and "is not JSON" in errors[0]


def test_a_missing_option_is_exit_2(capsys: pytest.CaptureFixture[str]) -> None:
    assert main(["import", "--manifest", "x"]) == 2
    assert "required" in capsys.readouterr().err
