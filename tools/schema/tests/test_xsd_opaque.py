"""A self-serializing field whose form the schema says is declared as written; one whose form it does not say is refused in neither form."""

import xml.etree.ElementTree as ET
from pathlib import Path

from schema_support import needs_xmllint

import schema_to_xsd as xsd
from schema_common import SCHEMA_VERSION, XS_NAMESPACE

OPAQUE = {"kind": "opaque"}
TEXT = {"kind": "opaque", "attributeText": True}


def flat(*names: str) -> dict:
    return {"kind": "opaque", "flatMembers": list(names)}


UI_FILE = (
    '<root><elements><element type="UIElement" anchor="TopRight" x="-16" width="304" padding="16" color="44,56,92,255" cornerRadius="14"/>'
    '<element type="UIElement"><color value="1"/></element></elements><tint>1,2,3,4</tint></root>'
)


def field(name: str, desc: dict) -> dict:
    return {"name": name, "type": desc, "attributes": {}}


def entry(name: str, fields: list[dict], parent: str = "") -> dict:
    return {"name": name, "parent": parent, "creatable": True, "abstract": False, "fields": fields}


def ui_schema() -> dict:
    element = entry("UIElement", [field("style", flat("anchor", "x", "width", "padding")), field("color", OPAQUE), field("box", flat("cornerRadius"))])
    panel = entry("Panel", [field("textColor", {"kind": "optional", "element": OPAQUE})])
    owner = entry(
        "Canvas",
        [
            field("elements", {"kind": "list", "element": {"kind": "pointer", "object": "UIElement"}}),
            field("widgets", {"kind": "list", "element": {"kind": "pointer", "object": "Widget"}}),
            field("special", {"kind": "object", "object": "Special"}),
            field("tint", OPAQUE),
        ],
    )
    types = [element, entry("Special", [], "UIElement"), panel, entry("Widget", [field("color", OPAQUE)]), owner]
    factories = [
        {"base": "UIElement", "elementName": "element", "derived": ["UIElement"]},
        {"base": "Widget", "elementName": "widget", "derived": ["Widget"]},
    ]
    return {"version": SCHEMA_VERSION, "types": types, "factories": factories}


def complex_types(type_name: str) -> dict[str, ET.Element]:
    root = ET.fromstring(xsd.build_xsd(ui_schema(), type_name, "root"))
    return {node.get("name"): node for node in root.iter(f"{{{XS_NAMESPACE}}}complexType")}


def named(node: ET.Element, tag: str) -> dict[str, ET.Element]:
    return {item.get("name"): item for item in node.iter(f"{{{XS_NAMESPACE}}}{tag}")}


def takes_any_attribute(node: ET.Element) -> bool:
    return node.find(f"{{{XS_NAMESPACE}}}anyAttribute") is not None


def test_an_opaque_field_is_an_optional_attribute_and_a_child_of_any_content():
    types = complex_types("Canvas")
    for owner, name in ((types["root_Canvas"], "tint"), (types["factory_Widget"], "color")):
        assert named(owner, "attribute")[name].get("type") == "xs:string"
        assert named(owner, "attribute")[name].get("use") == "optional"
        assert named(owner, "element")[name].get("type") == "xs:anyType"
    panel = complex_types("Panel")["root_Panel"]
    assert named(panel, "attribute")["textColor"].get("type") == "xs:string"
    assert named(panel, "element")["textColor"].get("type") == "xs:anyType"


def test_a_flat_field_gives_its_owner_the_members_and_no_name_of_its_own():
    types = complex_types("Canvas")
    for name in ("factory_UIElement", "type_Special"):
        attributes = named(types[name], "attribute")
        assert {"anchor", "x", "width", "padding", "cornerRadius"} <= set(attributes), name
        assert not {"style", "box"} & (set(attributes) | set(named(types[name], "element"))), name
    assert "anchor" in named(complex_types("UIElement")["root_UIElement"], "attribute")


def test_no_element_takes_an_attribute_the_schema_does_not_name():
    for name, node in complex_types("Canvas").items():
        assert node.find(f"{{{XS_NAMESPACE}}}anyAttribute") is None, name


def test_a_factory_takes_the_flat_members_of_a_derived_type_and_a_typed_attribute_wins():
    label = entry("UITextComponent", [field("wrap", {"kind": "bool"}), field("textEffects", flat("textOutline", "wrap"))])
    owner = entry("Holder", [field("components", {"kind": "list", "element": {"kind": "pointer", "object": "UIComponent"}})])
    factory = {"base": "UIComponent", "elementName": "component", "derived": ["UITextComponent"]}
    schema = {"version": SCHEMA_VERSION, "types": [entry("UIComponent", []), label, owner], "factories": [factory]}
    root = ET.fromstring(xsd.build_xsd(schema, "Holder", "root"))
    types = {node.get("name"): node for node in root.iter(f"{{{XS_NAMESPACE}}}complexType")}
    attributes = named(types["factory_UIComponent"], "attribute")
    assert attributes["textOutline"].get("type") == "xs:string"
    assert attributes["wrap"].get("type") == "xs:boolean"


def test_an_attribute_text_field_is_an_attribute_alone():
    panel = entry("Panel", [field("edges", TEXT), field("colors", {"kind": "list", "element": TEXT})])
    root = ET.fromstring(xsd.build_xsd({"version": SCHEMA_VERSION, "types": [panel], "factories": []}, "Panel", "root"))
    types = {node.get("name"): node for node in root.iter(f"{{{XS_NAMESPACE}}}complexType")}
    assert named(types["root_Panel"], "attribute")["edges"].get("type") == "xs:string"
    assert "edges" not in named(types["root_Panel"], "element")
    assert named(types[named(types["root_Panel"], "element")["colors"].get("type")], "element")["item"] is not None


@needs_xmllint
def test_a_ui_element_with_the_attributes_the_reader_takes_is_valid(tmp_path: Path):
    target = tmp_path / "Canvas.xsd"
    target.write_text(xsd.build_xsd(ui_schema(), "Canvas", "root"), encoding="utf-8")
    source = tmp_path / "Canvas.xml"
    source.write_text(UI_FILE, encoding="utf-8")
    assert xsd.validate_with_xmllint(target, source) == []


@needs_xmllint
def test_a_typo_in_an_attribute_of_a_flat_element_is_refused(tmp_path: Path):
    target = tmp_path / "Canvas.xsd"
    target.write_text(xsd.build_xsd(ui_schema(), "Canvas", "root"), encoding="utf-8")
    source = tmp_path / "Canvas.xml"
    source.write_text(UI_FILE.replace("cornerRadius", "cornerRadus"), encoding="utf-8")
    assert any("cornerRadus" in line for line in xsd.validate_with_xmllint(target, source))
