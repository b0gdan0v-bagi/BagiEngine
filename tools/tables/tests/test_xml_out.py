"""The three element shapes of the writer that a table with maps and child tables needs: a map cell, an entry of a map of objects, a child list."""

from cells import MapCell
from schema_model import Column
from xml_out import append_list, entry_element, item_element, render_document


def column(*path: str, kind: str = "string") -> Column:
    return Column(path=path, kind=kind)


def test_a_map_cell_is_a_child_element_of_entries_with_the_key_first() -> None:
    caps = Column(("caps",), "int32", map_of=True, key_kind="string")
    item = item_element([(column("id"), "u1"), (caps, MapCell((("width", "640"), ("height", "480"))))])
    assert render_document("Roster", ["Units"], [("units", [item])]).decode().splitlines()[2:] == [
        "<Roster>",
        "  <units>",
        '    <item id="u1">',
        "      <caps>",
        '        <entry key="width" value="640" />',
        '        <entry key="height" value="480" />',
        "      </caps>",
        "    </item>",
        "  </units>",
        "</Roster>",
    ]


def test_the_entry_of_a_map_of_objects_has_the_key_then_the_attributes_and_the_elements_of_the_row() -> None:
    entry = entry_element("1", [(column("name"), "Bash"), (column("stats", "atk", kind="int32"), "3")])
    assert entry.name == "entry"
    assert entry.attributes == [("key", "1"), ("name", "Bash")]
    assert [(child.name, child.attributes) for child in entry.children] == [("stats", [("atk", "3")])]


def test_a_child_list_is_appended_after_what_the_item_holds() -> None:
    item = item_element([(column("id"), "u1"), (column("stats", "atk", kind="int32"), "3")])
    append_list(item, "levels", [item_element([(column("id"), "l1")])])
    assert [child.name for child in item.children] == ["stats", "levels"]
    assert item.children[-1].children[0].attributes == [("id", "l1")]
