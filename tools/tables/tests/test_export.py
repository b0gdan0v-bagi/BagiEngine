"""`export`: the cells a config gives back, what the writer does to them, and every config the exporter refuses with the place in its XML."""

import json
from pathlib import Path

import pytest
from conftest import FIXTURES, TOOL_DIR, Workspace
from csv_table import read_sheet, write_sheet
from manifest import load_manifest
from schema_model import Schema
from table_export import ConfigFileError, ExportedConfig, export_config
from fake_executable import run_script, write_executable
from tables import main
from table_tree import ConfigTree, resolve_tables
from tables_common import MAX_ERRORS

FAKE_GAME = TOOL_DIR.parent / "schema" / "tests" / "fake_schema_game.py"
HEROES_XML = (FIXTURES / "expected" / "Heroes.xml").read_text(encoding="utf-8")
ROSTER_XML = (FIXTURES / "roster" / "expected" / "Roster.xml").read_text(encoding="utf-8")


def tree_of(manifest: Path, schema_file: Path = FIXTURES / "schema.json") -> ConfigTree:
    return resolve_tables(Schema(json.loads(schema_file.read_text(encoding="utf-8"))), load_manifest(manifest))[0]


def heroes(text: str = HEROES_XML) -> ExportedConfig:
    return export_config(tree_of(FIXTURES / "manifest.json"), text.encode("utf-8"), "Heroes.xml")


def roster(text: str = ROSTER_XML) -> ExportedConfig:
    return export_config(tree_of(FIXTURES / "roster" / "manifest.json"), text.encode("utf-8"), "Roster.xml")


def edited(text: str, old: str, new: str) -> str:
    assert old in text, f"{old!r} is not in the golden text"
    return text.replace(old, new, 1)


def errors_of(config: ExportedConfig) -> list[str]:
    return [str(error) for error in config.errors]


def test_the_heroes_config_gives_the_cells_of_its_three_rows() -> None:
    config = heroes()
    assert errors_of(config) == []
    [sheet] = config.sheets
    assert sheet.name == "Heroes"
    assert sheet.headers == ["id", "name", "role", "level", "hp", "crit", "boss", "tags", "drops", "title", "stats.atk", "stats.def"]
    assert sheet.rows == [
        ["hero_01", "Aria", "Archer", "12", "120", "0.25", "false", "a;b;c", "1;2;30", "", "15", "7"],
        ["hero_02", "Brann, the Bold", "Warrior", "90", "200", "1", "true", "boss;elite", "0;99", 'Warden of "the" gate <1>', "40", "25"],
        ["hero_03", "Cyra", "Mage", "1", "1", "0", "false", "", "", "", "", ""],
    ]


def test_the_roster_config_gives_the_cells_of_all_its_sheets() -> None:
    config = roster()
    assert errors_of(config) == []
    by_name = {sheet.name: sheet for sheet in config.sheets}
    assert list(by_name) == ["Factions", "Items", "Units", "UnitLevels", "Rewards", "Perks"]
    assert by_name["Items"].headers == ["id", "name", "cost.first", "cost.second"]
    assert by_name["Items"].rows[1] == ["potion", "Potion, red", "5", "3"]
    assert by_name["Units"].rows == [
        ["u_knight", "Knight", "frost", "u_mage;u_rogue", "hp=100;mp=20"],
        ["u_mage", "Mage", "ember", "u_knight", "hp=50;mp=100"],
        ["u_rogue", "Rogue", "", "", ""],
    ]
    assert by_name["UnitLevels"].headers == ["unit", "id", "xp", "hp"]
    assert by_name["UnitLevels"].rows == [["u_knight", "k1", "0", "100"], ["u_knight", "k2", "50", "140"], ["u_rogue", "r1", "0", "70"], ["u_rogue", "r2", "40", "90"]]
    assert by_name["Rewards"].rows == [["k1", "sword", "1"], ["k1", "potion", "2"], ["k2", "potion", "5"]]
    assert by_name["Perks"].headers == ["unit", "tier", "name", "power"]
    assert by_name["Perks"].rows == [["u_knight", "1", "Shield Wall", "3"], ["u_knight", "2", "Rally", "4"], ["u_rogue", "1", "Backstab", "5"]]


def test_a_value_in_another_spelling_comes_back_in_the_import_form() -> None:
    text = edited(edited(HEROES_XML, 'boss="false">', 'boss="FALSE">'), 'level="12"', 'level="+012"')
    assert heroes(text).sheets[0].rows[0][3:7] == ["12", "120", "0.25", "false"]


def test_a_config_without_a_table_element_gives_a_sheet_with_its_header_only() -> None:
    config = heroes('<HeroConfig>\n</HeroConfig>')
    assert errors_of(config) == []
    assert config.sheets[0].rows == []
    assert config.sheets[0].headers[0] == "id"


@pytest.mark.parametrize(
    "cells",
    [
        [["plain", "with, comma", 'with "quote"', "two\nlines", "ünï — 日本"]],
        [["", "a", "", "cr\rlone", " spaced "]],
        [["x", "y", "z", "w", "v"], ["1", "2", "3", "4", "5"]],
    ],
)
def test_the_written_sheet_is_read_back_as_the_same_cells(cells: list[list[str]], tmp_path: Path) -> None:
    headers = ["a", "b", "c", "d", "e"]
    data = write_sheet(headers, cells)
    assert not data.startswith(b"\xef\xbb\xbf")
    assert b"\r\n" not in data
    path = tmp_path / "S.csv"
    path.write_bytes(data)
    sheet = read_sheet("S", path)
    assert [header.name for header in sheet.headers] == headers
    assert [list(row.cells) for row in sheet.rows] == cells


def test_a_cell_is_quoted_only_when_it_needs_it() -> None:
    assert write_sheet(["a", "b"], [["x y", "p,q"], ['say "hi"', "l1\nl2"]]) == b'a,b\nx y,"p,q"\n"say ""hi""","l1\nl2"\n'


# ---- every refusal names the file and the place in its XML

HEROES_REFUSALS = [
    ("an attribute no column claims", 'hp="120"', 'hp="120" mana="3"', "Heroes.xml: heroes[1]/@mana: not a column of Hero: mana"),
    ("an attribute of a nested object", '<stats atk="15" def="7" />', '<stats atk="15" def="7" foo="1" />', "Heroes.xml: heroes[1]/stats/@foo: not a column of Hero: stats.foo"),
    ("an element no table claims", '<item id="hero_03" name="Cyra" role="Mage" level="1" hp="1" crit="0" boss="false" />', '<item id="hero_03" name="Cyra" role="Mage" level="1" hp="1" crit="0" boss="false"><bonus a="1" /></item>', "Heroes.xml: heroes[3]/bonus: an element no column or child table of the manifest claims: bonus"),
    ("a root field the manifest does not name", "  </heroes>\n", '  </heroes>\n  <names>\n    <item value="x" />\n  </names>\n', "Heroes.xml: names: an element no column or child table of the manifest claims: names"),
    ("a leading space of a string", 'name="Aria"', 'name=" Aria"', "Heroes.xml: heroes[1]/@name: the text has a leading or trailing space, which the import trims: ' Aria'"),
    ("an empty string that is present", 'title="Warden of', 'title="" x="Warden of', None),
    ("a value outside its range", 'hp="200"', 'hp="300"', "Heroes.xml: heroes[2]/@hp: 300 is above the range [1, 200]"),
    ("an unknown enum name", 'role="Mage" level="1"', 'role="Bard" level="1"', None),
    ("a semicolon in a list item", '<item value="a" />', '<item value="a;x" />', "Heroes.xml: heroes[1]/tags/item[1]/@value: the value 'a;x' holds ';', which separates the items of a cell"),
    ("an empty list item", '<item value="b" />', '<item value="" />', "Heroes.xml: heroes[1]/tags/item[2]/@value: the value is empty; the import refuses an empty item, so it cannot be written in a cell"),
    ("a list item without its value", '<item value="b" />', "<item />", "Heroes.xml: heroes[1]/tags/item[2]: the item has no 'value' attribute"),
    ("an item of a list out of range", '<item value="30" />', '<item value="100" />', "Heroes.xml: heroes[1]/drops: item 3: 100 is above the range [0, 99]"),
    ("a list item with a leading space", '<item value="a" />', '<item value=" a" />', "Heroes.xml: heroes[1]/tags/item[1]/@value: the value has a leading or trailing space, which the import trims: ' a'"),
    ("an empty nested object", '<stats atk="15" def="7" />', "<stats />", "Heroes.xml: heroes[1]/stats: the element 'stats' is empty; the import writes none for an empty value, so it cannot be exported (remove it)"),
    ("a nested object given twice", '<stats atk="15" def="7" />', '<stats atk="15" def="7" /><stats atk="1" />', "Heroes.xml: heroes[1]/stats: the element 'stats' is there 2 times, a value is given once"),
    ("a row with no value", "  </heroes>\n", "    <item />\n  </heroes>\n", "Heroes.xml: heroes[4]: a row with no value in any column; the import skips such a row"),
    ("a row that is not an item", "    <item id=\"hero_03\"", "    <hero id=\"hero_03\"", None),
    ("text inside an element", '<item id="hero_03" name="Cyra" role="Mage" level="1" hp="1" crit="0" boss="false" />', '<item id="hero_03" name="Cyra" role="Mage" level="1" hp="1" crit="0" boss="false">text</item>', None),
]


@pytest.mark.parametrize(("what", "old", "new", "expected"), HEROES_REFUSALS, ids=[case[0] for case in HEROES_REFUSALS])
def test_a_heroes_config_the_import_would_not_read_back_is_refused(what: str, old: str, new: str, expected: str | None) -> None:
    errors = errors_of(heroes(edited(HEROES_XML, old, new)))
    assert errors, what
    if expected is not None:
        assert errors == [expected]


def test_the_places_of_the_unpinned_refusals() -> None:
    assert errors_of(heroes(edited(HEROES_XML, 'title="Warden of', 'title="" x="Warden of'))) == [
        "Heroes.xml: heroes[2]/@title: the value is empty, which the import reads as no value; remove the attribute",
        "Heroes.xml: heroes[2]/@x: not a column of Hero: x",
    ]
    [unknown] = errors_of(heroes(edited(HEROES_XML, 'role="Mage" level="1"', 'role="Bard" level="1"')))
    assert unknown.startswith("Heroes.xml: heroes[3]/@role: 'Bard' is not a value of the enum")
    assert errors_of(heroes(edited(HEROES_XML, '    <item id="hero_03"', '    <hero id="hero_03"'))) == [
        "Heroes.xml: heroes/hero: an element no column or child table of the manifest claims: hero",
    ]
    [text] = errors_of(heroes(edited(HEROES_XML, 'boss="false" />', 'boss="false">text</item>')))
    assert text == "Heroes.xml: heroes[3]: text inside an element; a config holds attributes and elements only"


ROSTER_REFUSALS = [
    ("a repeated map key", '<entry key="mp" value="20" />', '<entry key="hp" value="20" />', "Roster.xml: units[1]/caps: item 2: duplicate key 'hp', first at item 1"),
    ("an equals sign in a map key", '<entry key="mp" value="20" />', '<entry key="m=p" value="20" />', "Roster.xml: units[1]/caps/entry[2]/@key: the key 'm=p' holds '=', which separates a key from its value in a cell"),
    ("a semicolon in a map value of a string key", '<entry key="mp" value="20" />', '<entry key="mp" value="2;0" />', "Roster.xml: units[1]/caps/entry[2]/@value: the value '2;0' holds ';', which separates the items of a cell"),
    ("a map value out of range", '<entry key="mp" value="20" />', '<entry key="mp" value="200" />', "Roster.xml: units[1]/caps: item 2: value: 200 is above the range [0, 100]"),
    ("a map entry without its key", '<entry key="mp" value="20" />', '<entry value="20" />', "Roster.xml: units[1]/caps/entry[2]: the entry has no 'key' attribute"),
    ("a perk without its key", '<entry key="2" name="Rally" power="4" />', '<entry name="Rally" power="4" />', "Roster.xml: units[1]/perks[2]: the entry has no 'key' attribute"),
    ("a parent without an id that has child rows", '<item id="u_knight" name="Knight" faction="frost">', '<item name="Knight" faction="frost">', "Roster.xml: units[1]: the row has no id, so the rows of 'levels' cannot name their parent"),
    ("an attribute of a child row", '<item id="k2" xp="50" hp="140">', '<item id="k2" xp="50" hp="140" zz="1">', "Roster.xml: units[1]/levels[2]/@zz: not a column of UnitLevel: zz"),
    ("an attribute of a pair", '<cost first="10" second="0" />', '<cost first="10" second="0" third="1" />', "Roster.xml: items[1]/cost/@third: not a column of Item: cost.third"),
    ("a pair half out of range", '<cost first="10" second="0" />', '<cost first="10" second="10000" />', "Roster.xml: items[1]/cost/@second: 10000 is above the range [0, 9999]"),
]


@pytest.mark.parametrize(("what", "old", "new", "expected"), ROSTER_REFUSALS, ids=[case[0] for case in ROSTER_REFUSALS])
def test_a_roster_config_the_import_would_not_read_back_is_refused(what: str, old: str, new: str, expected: str | None) -> None:
    errors = errors_of(roster(edited(ROSTER_XML, old, new)))
    assert errors, what
    if expected is not None:
        assert errors[0] == expected


def test_a_list_of_objects_the_manifest_does_not_claim_names_the_reason(tmp_path: Path) -> None:
    manifest = tmp_path / "tables.json"
    manifest.write_text(json.dumps({"version": 1, "configs": [{"file": "Odd", "type": "OddConfig", "tables": [{"field": "rows", "sheet": "Rows"}]}]}), encoding="utf-8")
    tree = tree_of(manifest, FIXTURES / "schema.json")
    text = '<OddConfig><rows><item ok="x"><points><item atk="1" /></points></item></rows></OddConfig>'
    [error] = export_config(tree, text.encode("utf-8"), "Odd.xml").errors
    assert str(error) == "Odd.xml: rows[1]/points: points: kind list of object is a child table, declare it in 'children' of the manifest"


def test_an_empty_child_list_is_refused() -> None:
    levels = '      <levels>\n        <item id="r1" xp="0" hp="70" />\n        <item id="r2" xp="40" hp="90" />\n      </levels>'
    errors = errors_of(roster(edited(ROSTER_XML, levels, "      <levels />")))
    assert errors[0] == "Roster.xml: units[3]/levels: the element 'levels' is empty; the import writes none for an empty value, so it cannot be exported (remove it)"


def test_a_root_of_another_type_is_refused() -> None:
    config = heroes(HEROES_XML.replace("HeroConfig", "RosterConfig"))
    assert errors_of(config) == ["Heroes.xml: RosterConfig: the root element is not HeroConfig, the type of config 'Heroes'"]
    assert config.sheets == []


@pytest.mark.parametrize("text", ["", "<HeroConfig>", "not xml", "<HeroConfig><heroes></HeroConfig>"])
def test_a_file_that_is_not_xml_is_a_config_file_error(text: str) -> None:
    with pytest.raises(ConfigFileError, match=r"Heroes\.xml is not well-formed XML"):
        heroes(text)


def test_a_doctype_is_refused_before_the_parser_sees_it() -> None:
    text = '<?xml version="1.0"?>\n<!DOCTYPE HeroConfig [<!ENTITY a "b">]>\n<HeroConfig/>'
    with pytest.raises(ConfigFileError, match="<!DOCTYPE>"):
        heroes(text)


# ---- the command

EXPORTED = FIXTURES / "exported"


def written_files(folder: Path, suffix: str) -> dict[str, bytes]:
    return {path.name: path.read_bytes() for path in sorted(folder.glob(f"*{suffix}"))}


@pytest.mark.parametrize(("fixture", "golden"), [("workspace", EXPORTED), ("roster", EXPORTED / "roster")])
def test_import_export_import_gives_the_same_bytes(fixture: str, golden: Path, request: pytest.FixtureRequest, tmp_path: Path) -> None:
    ws: Workspace = request.getfixturevalue(fixture)
    assert main(ws.import_args()) == 0
    first = written_files(ws.out_dir, ".xml")
    assert main(ws.export_args()) == 0
    assert written_files(ws.exported_dir, ".csv") == written_files(golden, ".csv")
    again = tmp_path / "again"
    assert main(["import", "--manifest", str(ws.manifest), "--schema", str(ws.schema), "--csv-dir", str(ws.exported_dir), "--out-dir", str(again)]) == 0
    assert written_files(again, ".xml") == first
    ws.out_dir = again
    assert main(ws.check_args()) == 0


def test_export_prints_a_line_per_sheet(roster: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    main(roster.import_args())
    capsys.readouterr()
    assert main(roster.export_args()) == 0
    names = ["Factions", "Items", "Units", "UnitLevels", "Rewards", "Perks"]
    assert capsys.readouterr().out.splitlines() == [f"wrote {roster.exported_dir / name}.csv" for name in names]


def test_a_config_with_an_attribute_no_column_claims_writes_nothing(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    main(workspace.import_args())
    workspace.heroes_xml.write_text(edited(HEROES_XML, 'hp="120"', 'hp="120" mana="3"'), encoding="utf-8")
    workspace.exported_dir.mkdir()
    old = workspace.exported_dir / "Heroes.csv"
    old.write_text("old", encoding="utf-8")
    capsys.readouterr()
    assert main(workspace.export_args("--force")) == 1
    assert capsys.readouterr().err.splitlines() == ["Heroes.xml: heroes[1]/@mana: not a column of Hero: mana", "1 error(s), nothing written"]
    assert old.read_text(encoding="utf-8") == "old"


def test_many_errors_are_listed_up_to_the_cap(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    rows = "".join(f'    <item id="h{number}" mana="1" />\n' for number in range(MAX_ERRORS + 5))
    workspace.out_dir.mkdir()
    workspace.heroes_xml.write_text(f"<HeroConfig>\n  <heroes>\n{rows}  </heroes>\n</HeroConfig>", encoding="utf-8")
    assert main(workspace.export_args()) == 1
    lines = capsys.readouterr().err.splitlines()
    assert len(lines) == MAX_ERRORS + 2
    assert lines[-2:] == ["... 5 more", f"{MAX_ERRORS + 5} error(s), nothing written"]
    assert not workspace.exported_dir.exists()


def test_a_sheet_that_exists_is_kept_without_force_and_replaced_with_it(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    main(workspace.import_args())
    workspace.exported_dir.mkdir()
    sheet = workspace.exported_dir / "Heroes.csv"
    sheet.write_text("mine", encoding="utf-8")
    capsys.readouterr()
    assert main(workspace.export_args()) == 1
    err = capsys.readouterr().err
    assert f"{sheet}: the sheet exists" in err
    assert "--force" in err
    assert "notes and column order" in err
    assert sheet.read_text(encoding="utf-8") == "mine"
    assert main(workspace.export_args("--force")) == 0
    assert sheet.read_bytes() == (EXPORTED / "Heroes.csv").read_bytes()


def test_a_missing_config_is_exit_2(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    assert main(workspace.export_args()) == 2
    assert f"tables: cannot read {workspace.heroes_xml}" in capsys.readouterr().err
    assert not workspace.exported_dir.exists()


def test_a_config_that_is_not_xml_is_exit_2(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.out_dir.mkdir()
    workspace.heroes_xml.write_text("<HeroConfig>", encoding="utf-8")
    assert main(workspace.export_args()) == 2
    assert "tables: Heroes.xml is not well-formed XML" in capsys.readouterr().err
    assert not workspace.exported_dir.exists()


def test_a_bad_manifest_is_exit_2(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.manifest.write_text("{", encoding="utf-8")
    assert main(workspace.export_args()) == 2
    assert capsys.readouterr().err.startswith("tables: ")


def test_a_command_line_without_a_schema_is_a_usage_error(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    args = ["export", "--manifest", str(workspace.manifest), "--out-dir", str(workspace.out_dir), "--csv-dir", str(workspace.exported_dir)]
    assert main(args) == 2
    assert "give the schema in exactly one way" in capsys.readouterr().err


def test_the_game_and_its_preset_give_the_schema_to_export(workspace: Workspace, tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv("FAKE_SCHEMA_FILE", str(workspace.schema))
    main(workspace.import_args())
    game = write_executable(tmp_path / "FakeGame", run_script(FAKE_GAME))
    args = ["export", "--manifest", str(workspace.manifest), "--out-dir", str(workspace.out_dir), "--csv-dir", str(workspace.exported_dir)]
    assert main([*args, "--exe", str(game)]) == 0
    assert (workspace.exported_dir / "Heroes.csv").read_bytes() == (EXPORTED / "Heroes.csv").read_bytes()
    write_executable(tmp_path / "repo" / "build" / "debug" / "bin" / "Game", run_script(FAKE_GAME))
    assert main([*args, "--preset", "debug", "--game", "Game", "--root", str(tmp_path / "repo"), "--force"]) == 0
