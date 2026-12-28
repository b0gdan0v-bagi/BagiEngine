"""A self-serializing field may be written as one attribute or as attributes of its owner; the XSD must not refuse either."""

import xml.etree.ElementTree as ET
from pathlib import Path

from schema_support import needs_xmllint

import schema_to_xsd as xsd
from schema_common import SCHEMA_VERSION, XS_NAMESPACE

OPAQUE = {"kind": "opaque"}
UI_FILE = (
    '<root><elements><element type="UIElement" anchor="TopRight" x="-16" width="304" padding="16" color="44,56,92,255" cornerRadius="14"/>'
    '<element type="UIElement"><color value="1"/><style/></element></elements><tint>1,2,3,4</tint></root>'
)


def field(name: str, desc: dict) -> dict:
    return {"name": name, "type": desc, "attributes": {}}


def entry(name: str, fields: list[dict], parent: str = "") -> dict:
    return {"name": name, "parent": parent, "creatable": True, "abstract": False, "fields": fields}


def ui_schema() -> dict:
    element = entry("UIElement", [field("style", OPAQUE), field("color", OPAQUE), field("box", OPAQUE)])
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


def test_an_element_with_a_flat_field_takes_any_attribute_and_keeps_its_children():
    types = complex_types("Canvas")
    for name in ("factory_UIElement", "type_Special"):
        assert takes_any_attribute(types[name]), name
        assert {"style", "color", "box"} <= set(named(types[name], "element")), name
    assert takes_any_attribute(complex_types("UIElement")["root_UIElement"])


def test_an_element_without_a_flat_field_stays_closed():
    types = complex_types("Canvas")
    assert not takes_any_attribute(types["factory_Widget"])
    assert not takes_any_attribute(types["root_Canvas"])


def test_a_factory_takes_any_attribute_when_only_a_derived_type_has_the_flat_field():
    label = entry("UITextComponent", [field("textEffects", OPAQUE)])
    owner = entry("Holder", [field("components", {"kind": "list", "element": {"kind": "pointer", "object": "UIComponent"}})])
    factory = {"base": "UIComponent", "elementName": "component", "derived": ["UITextComponent"]}
    schema = {"version": SCHEMA_VERSION, "types": [entry("UIComponent", []), label, owner], "factories": [factory]}
    root = ET.fromstring(xsd.build_xsd(schema, "Holder", "root"))
    types = {node.get("name"): node for node in root.iter(f"{{{XS_NAMESPACE}}}complexType")}
    assert takes_any_attribute(types["factory_UIComponent"])


@needs_xmllint
def test_a_ui_element_with_the_attributes_the_reader_takes_is_valid(tmp_path: Path):
    target = tmp_path / "Canvas.xsd"
    target.write_text(xsd.build_xsd(ui_schema(), "Canvas", "root"), encoding="utf-8")
    source = tmp_path / "Canvas.xml"
    source.write_text(UI_FILE, encoding="utf-8")
    assert xsd.validate_with_xmllint(target, source) == []
