#!/usr/bin/env python3
"""Turns the JSON of the control method `schema` into an XSD 1.0 per config file, so an editor completes and checks `config/*.xml`.

    schema_to_xsd.py schema.json --config-dir config --out-dir xsd [--bind Stem=Type[@element]] [--vscode-settings] [--check]

Every `config/<Stem>.xml` whose type is known gets `<out-dir>/<Stem>.xsd`; the others are listed with the reason ("not covered").
The type of a file is, in this order: a `--bind` for its stem; the type named like the stem; the type named like its root element.
`Type@element` says the type sits one element down (`<root><window width=""/></root>` is `SDLWindowConfig@window`).

The engine reads a list that is not of a factory under any element name, and XSD 1.0 cannot say "any name of this type". Such a
list accepts `item`, the singular of its field name and the names the file uses, so another name first written after the export
needs a new export.

The XSD follows the XML the serializers write (schema_common.py). XSD 1.0 cannot say "the attributes of this element depend on its
`type`", so a factory element is declared once per factory base with the union of the attributes and children of its derived types, all
optional: it catches an unknown name or value, not an attribute that belongs to another derived type. A field the schema describes as
`opaque` (a class with a hand-written Serialize) is a string attribute and a child of any content. A `value` field (`Value<T>`, Values/CLAUDE.md, "Loading") is typed by
the forms the loader reads: the plain attribute and an element with `value`, `from`, `expr`, `kind`, `tree` for an attribute type `T`;
the members of `T` plus the same keys for a reflected `T`; any other attribute and child beside `from`, `expr`, `kind` for an opaque
`T`. `from` and `expr` are text here, and XSD 1.0 cannot say "`value` or `from`". Standard library only.
"""

import argparse
import hashlib
import json
import math
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Mapping

sys.path.insert(0, str(Path(__file__).resolve().parent))

from schema_common import (  # noqa: E402
    CONFIG_EXTENSION,
    CONTENT_ROOTS,
    CONTENT_VERSION_ATTRIBUTE,
    ENABLED_ATTRIBUTE,
    ENTRY_ELEMENT,
    EXIT_BAD_USAGE,
    EXIT_FAILED,
    EXIT_PASSED,
    EXIT_SKIPPED,
    EXPR_ATTRIBUTE,
    FROM_ATTRIBUTE,
    INDEX_ATTRIBUTE,
    INTEGER_KINDS,
    ITEM_ELEMENT,
    KEY_ATTRIBUTE,
    KIND_ATTRIBUTE,
    NODE_REFERENCE_ATTRIBUTE,
    NODE_TYPE,
    PAIR_FIRST,
    PAIR_SECOND,
    PATCHABLE_FACTORIES,
    PATCH_ELEMENTS,
    SCALAR_XSD_TYPES,
    TREE_ELEMENT,
    TYPE_ATTRIBUTE,
    VALUE_KIND,
    VALUE_KIND_NAMES,
    VALUE_NAME,
    XS_ANY_TYPE,
    XS_BOOLEAN,
    XS_INTEGER,
    XS_NAMESPACE,
    XS_PREFIX,
    XS_STRING,
    XS_UNSIGNED_INTEGER,
    XSD_EXTENSION,
    SchemaError,
    check_version,
)

XML_DECLARATION = '<?xml version="1.0" encoding="UTF-8"?>\n'
BIND_SEPARATOR = "="
WRAPPER_SEPARATOR = "@"
NCNAME_FORBIDDEN = re.compile(r"[^A-Za-z0-9_.-]")
WORD = re.compile(r"[A-Z]+(?=[A-Z][a-z])|[A-Z][a-z0-9]*|[A-Z]+|[a-z0-9]+")
XMLLINT = "xmllint"
XMLLINT_SUMMARY_ENDINGS = ("validates", "fails to validate")  # the closing line of a report, which says nothing about where
XMLLINT_ERROR_LIMIT = 5  # lines of xmllint's report that go into a failure message
# (type, field) whose class writes its members as attributes of the owner's element. The schema only says `opaque` of them and
# should say this itself; until it does, a type added in C++ with such a field is named here.
FLAT_FIELDS = frozenset({("UIElement", "style"), ("UIElement", "box"), ("UITextComponent", "textEffects")})


@dataclass(frozen=True)
class Attribute:
    name: str
    simple: str  # an `xs:` type or the name of a simple type of the XSD
    required: bool = False
    doc: str = ""


@dataclass(frozen=True)
class Child:
    name: str
    complex: str  # the name of a complex type of the XSD, or `xs:anyType`
    required: bool = False
    doc: str = ""


@dataclass(frozen=True)
class Content:
    """What an element holds: attributes and child elements. `repeated`: any of the children, any number of times, in any order.

    `open`: any other attribute and child element too (`lax`); an open content has no children of its own, since a named child beside
    `xs:any` would break the unique particle attribution rule of XSD 1.0.

    `any_attribute`: any other attribute too (`lax`), with the named children kept.

    `patchable`: the patch elements of an override too, any number of them anywhere among the children, their content unchecked. XSD 1.0
    lets nothing repeat beside the members of an `xs:all`, so the children are a repeated choice and a child written twice passes.
    """

    attributes: tuple[Attribute, ...] = ()
    children: tuple[Child, ...] = ()
    repeated: bool = False
    open: bool = False
    patchable: bool = False
    any_attribute: bool = False


@dataclass(frozen=True)
class SimpleRestriction:
    base: str
    enumeration: tuple[str, ...] = ()
    minimum: str | None = None
    maximum: str | None = None
    max_length: int | None = None


@dataclass(frozen=True)
class Binding:
    type_name: str
    wrapper: str | None = None  # the element of the file's root that holds the type's fields


@dataclass
class FileResult:
    stem: str
    root: str | None
    type_name: str | None
    reason: str = ""
    xsd: Path | None = None


def conventional_element_name(base: str) -> str:
    """The element a list of a factory base is written with when the schema has no `elementName`: the last word of the class name, lower case.

    `IComponent` is `component`, `SceneNode` is `node`: what the meta generator makes of the class names.
    """
    words = WORD.findall(base)
    return words[-1].lower() if words else base.lower()


def ncname(text: str) -> str:
    cleaned = NCNAME_FORBIDDEN.sub("_", text)
    return cleaned if cleaned and (cleaned[0].isalpha() or cleaned[0] == "_") else f"_{cleaned}"


def number_text(value: float, integer: bool, round_up: bool) -> str:
    if integer:
        return str(math.ceil(value) if round_up else math.floor(value))
    return str(int(value)) if float(value).is_integer() else repr(float(value))


def singular(name: str) -> str | None:
    """`tracks` is `track`, `entries` is `entry`; None for a name with no such ending."""
    if name.endswith("ies") and len(name) > 3:
        return f"{name[:-3]}y"
    return name[:-1] if name.endswith("s") and len(name) > 1 else None


def child_element_names(root: ET.Element) -> dict[str, tuple[str, ...]]:
    """For every element tag of a parsed file the tags of its children, those an XSD can declare."""
    found: dict[str, set[str]] = {}
    for element in root.iter():
        found.setdefault(element.tag, set()).update(child.tag for child in element if ncname(child.tag) == child.tag)
    return {tag: tuple(sorted(names)) for tag, names in found.items() if names}


class XsdBuilder:
    """The XSD of one config file: the complex types reachable from its root type, named and shared."""

    def __init__(self, schema: dict[str, Any], child_names: Mapping[str, tuple[str, ...]] | None = None) -> None:
        check_version(schema)
        self.child_names: Mapping[str, tuple[str, ...]] = child_names or {}
        self.types: dict[str, dict[str, Any]] = {entry["name"]: entry for entry in schema.get("types", [])}
        self.factories: dict[str, dict[str, Any]] = {entry["base"]: entry for entry in schema.get("factories", [])}
        self.complex_types: dict[str, Content | None] = {}  # None: reserved, being made (a type that holds itself)
        self.simple_types: dict[str, SimpleRestriction] = {}
        self._complex_names: dict[Content, str] = {}
        self._simple_names: dict[SimpleRestriction, str] = {}
        self._value_objects_in_progress: set[str] = set()  # a reflected `T` of a `Value<T>` that holds a `Value<T>` itself

    # ---- naming and sharing

    def _intern_complex(self, content: Content) -> str:
        if not content.attributes and not content.children and not content.open and not content.any_attribute:
            content = Content()
        name = self._complex_names.get(content)
        if name is None:
            name = f"anon{len(self._complex_names) + 1}"
            self._complex_names[content] = name
            self.complex_types[name] = content
        return name

    def _intern_simple(self, restriction: SimpleRestriction, prefix: str) -> str:
        name = self._simple_names.get(restriction)
        if name is None:
            digest = hashlib.sha1(repr(restriction).encode("utf-8")).hexdigest()[:8]
            name = f"{prefix}_{digest}"
            self._simple_names[restriction] = name
            self.simple_types[name] = restriction
        return name

    # ---- simple values: one attribute

    def _simple_for(self, desc: dict[str, Any], attributes: dict[str, Any]) -> str | None:
        kind = desc.get("kind")
        if kind == "enum":
            return self._intern_simple(SimpleRestriction(XS_STRING, enumeration=tuple(desc.get("values", []))), "enum")
        base = SCALAR_XSD_TYPES.get(kind)
        if base is None:
            return None
        restriction = SimpleRestriction(base)
        if kind == "string" and desc.get("capacity"):
            restriction = SimpleRestriction(base, max_length=int(desc["capacity"]))
        if kind != "bool" and kind != "string" and "range" in attributes:
            low, high = attributes["range"]
            integer = kind in INTEGER_KINDS
            restriction = SimpleRestriction(base, minimum=number_text(low, integer, True), maximum=number_text(high, integer, False))
        if restriction == SimpleRestriction(base):
            return base
        return self._intern_simple(restriction, "limited")

    # ---- members of a type

    def _chain(self, name: str) -> list[dict[str, Any]]:
        """A type and its parents, the type first."""
        chain: list[dict[str, Any]] = []
        seen: set[str] = set()
        current: dict[str, Any] | None = self.types.get(name)
        while current is not None and current["name"] not in seen:
            seen.add(current["name"])
            chain.append(current)
            parent = current.get("parent")
            current = self.types.get(parent) if parent else None
        return chain

    def _has_flat_field(self, name: str) -> bool:
        return any((entry["name"], item["name"]) in FLAT_FIELDS for entry in self._chain(name) for item in entry.get("fields", []))

    def _members_of_type(self, name: str) -> tuple[list[Attribute], list[Child]]:
        """The attributes and children of a type with those of its parents (the parent's first); a later field of a name replaces an earlier."""
        attributes: dict[str, Attribute] = {}
        children: dict[str, Child] = {}
        for entry in reversed(self._chain(name)):
            for item in entry.get("fields", []):
                attributes.pop(item["name"], None)
                children.pop(item["name"], None)
                for member in self._member(item["name"], item["type"], item.get("attributes", {}), item.get("attributes", {}).get("required", False)):
                    if isinstance(member, Attribute):
                        attributes[member.name] = member
                    else:
                        children[member.name] = member
        if name == NODE_TYPE:
            attributes[NODE_REFERENCE_ATTRIBUTE] = Attribute(NODE_REFERENCE_ATTRIBUTE, XS_STRING)  # `<node ref="..."/>`, expanded by the loader
        return list(attributes.values()), list(children.values())

    def _member(self, name: str, desc: dict[str, Any], attributes: dict[str, Any], required: bool) -> list[Attribute | Child]:
        """What a field is in its parent: an attribute or a child element, both for a `Value<T>` of an attribute type `T`."""
        doc = attributes.get("tooltip", "")
        if desc.get("kind") == "optional" and "element" in desc:
            return self._member(name, desc["element"], attributes, False)
        if desc.get("kind") == VALUE_KIND:
            return self._value_members(name, desc, attributes, doc)
        simple = self._simple_for(desc, attributes)
        if simple is not None:
            return [Attribute(name, simple, required, doc)]
        if desc.get("kind") == "opaque":  # a hand-written Serialize: one attribute text or an element, and the schema does not say which
            return [Attribute(name, XS_STRING, False, doc), Child(name, XS_ANY_TYPE, False, doc)]
        return [Child(name, self._complex_for(desc, attributes, name), required, doc)]

    # ---- a Value<T> field

    def _value_members(self, name: str, desc: dict[str, Any], attributes: dict[str, Any], doc: str) -> list[Attribute | Child]:
        """The plain attribute (a `T` that is one) and the element of the field; neither is required, as XSD 1.0 cannot say "one of the two"."""
        element = desc.get("element") or {}
        members: list[Attribute | Child] = []
        simple = self._simple_for(element, attributes)
        if simple is not None:
            members.append(Attribute(name, simple, False, doc))
        members.append(Child(name, self._intern_complex(self._value_content(element, attributes)), False, doc))
        return members

    def _value_content(self, element: dict[str, Any], attributes: dict[str, Any]) -> Content:
        """The element of a `Value<T>`: the keys the loader reads (`from`, `expr`, `kind`, `tree`) and the literal of `T` in its own form."""
        keys = (Attribute(FROM_ATTRIBUTE, XS_STRING), Attribute(EXPR_ATTRIBUTE, XS_STRING), Attribute(KIND_ATTRIBUTE, self._intern_simple(SimpleRestriction(XS_STRING, enumeration=VALUE_KIND_NAMES), "enum")))
        simple = self._simple_for(element, attributes)
        if simple is not None:
            return Content((Attribute(VALUE_NAME, simple), *keys), (Child(TREE_ELEMENT, XS_ANY_TYPE),))
        name = element.get("object")
        if element.get("kind") == "object" and name in self.types and name not in self._value_objects_in_progress:
            self._value_objects_in_progress.add(name)
            members = self._members_of_type(name)
            self._value_objects_in_progress.discard(name)
            reserved = {VALUE_NAME, TREE_ELEMENT, *(key.name for key in keys)}
            literal_attributes = tuple(Attribute(a.name, a.simple, False, a.doc) for a in members[0] if a.name not in reserved)
            literal_children = tuple(Child(c.name, c.complex, False, c.doc) for c in members[1] if c.name not in reserved)
            return Content((*literal_attributes, *keys), (*literal_children, Child(TREE_ELEMENT, XS_ANY_TYPE)), any_attribute=self._has_flat_field(name))
        return Content(keys, open=True)

    # ---- element bodies

    def _object_type(self, name: str) -> str:
        type_name = f"type_{ncname(name)}"
        if type_name not in self.complex_types:
            self.complex_types[type_name] = None
            attributes, children = self._members_of_type(name)
            self.complex_types[type_name] = Content(tuple(attributes), tuple(children), any_attribute=self._has_flat_field(name))
        return type_name

    def _factory_type(self, base: str) -> str:
        type_name = f"factory_{ncname(base)}"
        if type_name not in self.complex_types:
            self.complex_types[type_name] = None
            self.complex_types[type_name] = self._factory_content(base)
        return type_name

    def _factory_content(self, base: str) -> Content:
        derived = sorted(name for name in self.factories[base].get("derived", []) if self.types.get(name, {}).get("creatable"))
        type_simple = self._intern_simple(SimpleRestriction(XS_STRING, enumeration=tuple(derived)), "enum") if derived else XS_STRING
        # A factory that can make its own base (`<node/>` for SceneNode) makes it when `type` is missing; an abstract one cannot
        type_required = bool(self.types.get(base, {}).get("abstract", True))
        attributes: dict[str, Attribute] = {
            TYPE_ATTRIBUTE: Attribute(TYPE_ATTRIBUTE, type_simple, required=type_required),
            ENABLED_ATTRIBUTE: Attribute(ENABLED_ATTRIBUTE, XS_BOOLEAN),
        }
        children: dict[str, Child] = {}
        for name in derived:
            own_attributes, own_children = self._members_of_type(name)
            for attribute in own_attributes:
                known = attributes.get(attribute.name)
                optional = Attribute(attribute.name, attribute.simple, False, attribute.doc)
                if attribute.name in (TYPE_ATTRIBUTE, ENABLED_ATTRIBUTE):
                    continue
                if known is None:
                    attributes[attribute.name] = optional
                elif known.simple != attribute.simple:
                    attributes[attribute.name] = Attribute(attribute.name, XS_STRING, False, known.doc)
            for child in own_children:
                known_child = children.get(child.name)
                optional_child = Child(child.name, child.complex, False, child.doc)
                if known_child is None:
                    children[child.name] = optional_child
                elif known_child.complex != child.complex:
                    children[child.name] = Child(child.name, XS_ANY_TYPE, False, known_child.doc)
        any_attribute = any(self._has_flat_field(name) for name in derived)
        return Content(tuple(attributes.values()), tuple(children.values()), patchable=base in PATCHABLE_FACTORIES, any_attribute=any_attribute)

    def _pointee(self, desc: dict[str, Any]) -> str | None:
        name = desc.get("object")
        return name if name in self.types or name in self.factories else None

    def _complex_for(self, desc: dict[str, Any], attributes: dict[str, Any], field: str | None = None) -> str:
        """The complex type of the element a field of this type is: its own element in the parent, named `field` when it has a name."""
        kind = desc.get("kind")
        if kind in ("object", "pointer"):
            name = self._pointee(desc)
            if name is None:
                return XS_ANY_TYPE
            return self._factory_type(name) if name in self.factories else self._object_type(name)
        if kind == "list":
            return self._intern_complex(Content(children=self._list_children(desc.get("element"), attributes, field), repeated=True))
        if kind == "map":
            return self._intern_complex(Content(children=(Child(ENTRY_ELEMENT, self._entry_type(desc, attributes)),), repeated=True))
        content = self._body(desc, attributes)
        return XS_ANY_TYPE if content is None else self._intern_complex(content)

    def _list_children(self, element: dict[str, Any] | None, attributes: dict[str, Any], field: str | None) -> tuple[Child, ...]:
        if element is not None and element.get("kind") == "pointer":
            base = self._pointee(element)
            if base is not None and base in self.factories:
                name = self.factories[base].get("elementName") or conventional_element_name(base)
                return (Child(name, self._factory_type(base)),)
        complex_type = XS_ANY_TYPE if element is None else self._body_type(element, attributes)
        names = [ITEM_ELEMENT]
        if field is not None:
            names += [name for name in (singular(field),) if name is not None]
            names += self.child_names.get(field, ())
        return tuple(Child(name, complex_type) for name in dict.fromkeys(names))

    def _entry_type(self, desc: dict[str, Any], attributes: dict[str, Any]) -> str:
        key = desc.get("key") or {}
        key_simple = self._simple_for(key, {}) or XS_STRING
        key_attribute = Attribute(KEY_ATTRIBUTE, key_simple, required=True)
        content = self._body(desc.get("element") or {}, attributes)
        if content is None:
            return XS_ANY_TYPE
        return self._intern_complex(Content((key_attribute, *content.attributes), content.children, content.repeated, content.open, any_attribute=content.any_attribute))

    def _body_type(self, desc: dict[str, Any], attributes: dict[str, Any]) -> str:
        """The type of an element that holds a value as its own body (an item of a list)."""
        kind = desc.get("kind")
        if kind in ("object", "pointer", "list", "map"):
            return self._complex_for(desc, attributes)
        content = self._body(desc, attributes)
        return XS_ANY_TYPE if content is None else self._intern_complex(content)

    def _body(self, desc: dict[str, Any], attributes: dict[str, Any]) -> Content | None:
        """What an element holds when it is the value itself (an item, an entry, an alternative): None for any content."""
        kind = desc.get("kind")
        simple = self._simple_for(desc, attributes)
        if simple is not None:
            return Content((Attribute(VALUE_NAME, simple),))
        if kind == "optional":
            return self._body(desc.get("element") or {}, attributes)
        if kind == VALUE_KIND:
            return self._value_content(desc.get("element") or {}, attributes)
        if kind in ("object", "pointer"):
            name = self._pointee(desc)
            if name is None:
                return None
            if name in self.factories:
                return self._factory_content(name)
            members = self._members_of_type(name)
            return Content(tuple(members[0]), tuple(members[1]), any_attribute=self._has_flat_field(name))
        if kind == "pair":
            members = [*self._member(PAIR_FIRST, desc.get("key") or {}, attributes, False), *self._member(PAIR_SECOND, desc.get("element") or {}, attributes, False)]
            return Content(tuple(m for m in members if isinstance(m, Attribute)), tuple(m for m in members if isinstance(m, Child)))
        if kind == "variant":
            return self._variant_content(desc, attributes)
        return None

    def _variant_content(self, desc: dict[str, Any], attributes: dict[str, Any]) -> Content:
        alternatives = desc.get("alternatives", [])
        index = self._intern_simple(SimpleRestriction(XS_INTEGER, minimum="0", maximum=str(max(len(alternatives) - 1, 0))), "limited")
        scalar_types = {simple for alt in alternatives if (simple := self._simple_for(alt, attributes)) is not None}
        child_types = {self._complex_for(alt, attributes) for alt in alternatives if self._simple_for(alt, attributes) is None and alt.get("kind") not in ("opaque", "unknown", "void")}
        children: list[Child] = []
        attributes_out = [Attribute(INDEX_ATTRIBUTE, index, required=True)]
        if scalar_types:
            attributes_out.append(Attribute(VALUE_NAME, next(iter(scalar_types)) if len(scalar_types) == 1 else XS_STRING))
        if child_types:
            children.append(Child(VALUE_NAME, next(iter(child_types)) if len(child_types) == 1 else XS_ANY_TYPE))
        return Content(tuple(attributes_out), tuple(children))

    # ---- one config file

    def root_type(self, type_name: str, root_element: str, wrapper: str | None) -> str:
        """The complex type of the file's root element: the type's own content (or the wrapper element holding it) plus `contentVersion`."""
        if type_name not in self.types:
            raise SchemaError(f"the schema has no type '{type_name}'")
        if wrapper is None:
            attributes, children = self._members_of_type(type_name)
        else:
            attributes, children = [], [Child(wrapper, self._object_type(type_name))]
        if root_element in CONTENT_ROOTS:
            attributes.append(Attribute(CONTENT_VERSION_ATTRIBUTE, XS_UNSIGNED_INTEGER))
        name = f"root_{ncname(type_name)}"
        self.complex_types[name] = Content(tuple(attributes), tuple(children), any_attribute=wrapper is None and self._has_flat_field(type_name))
        return name

    def render(self, root_element: str, root_type: str) -> str:
        ET.register_namespace(XS_PREFIX, XS_NAMESPACE)
        schema = ET.Element(f"{{{XS_NAMESPACE}}}schema")
        ET.SubElement(schema, f"{{{XS_NAMESPACE}}}element", {"name": root_element, "type": root_type})
        for name in sorted(self.simple_types):
            self._render_simple(schema, name, self.simple_types[name])
        for name in sorted(self.complex_types):
            content = self.complex_types[name]
            if content is not None:
                self._render_complex(schema, name, content)
        ET.indent(schema, space="  ")
        return XML_DECLARATION + ET.tostring(schema, encoding="unicode") + "\n"

    @staticmethod
    def _render_simple(schema: ET.Element, name: str, restriction: SimpleRestriction) -> None:
        simple = ET.SubElement(schema, f"{{{XS_NAMESPACE}}}simpleType", {"name": name})
        node = ET.SubElement(simple, f"{{{XS_NAMESPACE}}}restriction", {"base": restriction.base})
        for value in restriction.enumeration:
            ET.SubElement(node, f"{{{XS_NAMESPACE}}}enumeration", {"value": value})
        if restriction.minimum is not None:
            ET.SubElement(node, f"{{{XS_NAMESPACE}}}minInclusive", {"value": restriction.minimum})
        if restriction.maximum is not None:
            ET.SubElement(node, f"{{{XS_NAMESPACE}}}maxInclusive", {"value": restriction.maximum})
        if restriction.max_length is not None:
            ET.SubElement(node, f"{{{XS_NAMESPACE}}}maxLength", {"value": str(restriction.max_length)})

    @staticmethod
    def _annotate(parent: ET.Element, doc: str) -> None:
        if doc:
            annotation = ET.SubElement(parent, f"{{{XS_NAMESPACE}}}annotation")
            ET.SubElement(annotation, f"{{{XS_NAMESPACE}}}documentation").text = doc

    def _render_complex(self, schema: ET.Element, name: str, content: Content) -> None:
        node = ET.SubElement(schema, f"{{{XS_NAMESPACE}}}complexType", {"name": name})
        if content.open:
            group = ET.SubElement(node, f"{{{XS_NAMESPACE}}}sequence")
            ET.SubElement(group, f"{{{XS_NAMESPACE}}}any", {"minOccurs": "0", "maxOccurs": "unbounded", "processContents": "lax"})
        elif content.patchable or (content.repeated and content.children):
            group = ET.SubElement(node, f"{{{XS_NAMESPACE}}}choice", {"minOccurs": "0", "maxOccurs": "unbounded"})
            patches = tuple(Child(patch, XS_ANY_TYPE) for patch in PATCH_ELEMENTS) if content.patchable else ()
            for child in (*content.children, *patches):
                element = ET.SubElement(group, f"{{{XS_NAMESPACE}}}element", {"name": child.name, "type": child.complex})
                self._annotate(element, child.doc)
        elif content.children:
            group = ET.SubElement(node, f"{{{XS_NAMESPACE}}}all")
            for child in content.children:
                attrs = {"name": child.name, "type": child.complex, "minOccurs": "1" if child.required else "0"}
                element = ET.SubElement(group, f"{{{XS_NAMESPACE}}}element", attrs)
                self._annotate(element, child.doc)
        for attribute in content.attributes:
            attrs = {"name": attribute.name, "type": attribute.simple, "use": "required" if attribute.required else "optional"}
            element = ET.SubElement(node, f"{{{XS_NAMESPACE}}}attribute", attrs)
            self._annotate(element, attribute.doc)
        if content.open or content.any_attribute:
            ET.SubElement(node, f"{{{XS_NAMESPACE}}}anyAttribute", {"processContents": "lax"})


def build_xsd(schema: dict[str, Any], type_name: str, root_element: str, wrapper: str | None = None, child_names: Mapping[str, tuple[str, ...]] | None = None) -> str:
    """The XSD text of a file whose root element is `root_element` and whose content is `type_name` (inside `wrapper` when given).

    `child_names` is child_element_names of that file: the names its lists may use beside `item` and the singular.
    """
    builder = XsdBuilder(schema, child_names)
    return builder.render(root_element, builder.root_type(type_name, root_element, wrapper))


def parse_binding(text: str) -> tuple[str, Binding]:
    """`Stem=Type` or `Stem=Type@element`."""
    stem, separator, rest = text.partition(BIND_SEPARATOR)
    type_name, _, wrapper = rest.partition(WRAPPER_SEPARATOR)
    if not separator or not stem or not type_name:
        raise ValueError(f"a binding is Stem=Type or Stem=Type{WRAPPER_SEPARATOR}element, not '{text}'")
    return stem, Binding(type_name, wrapper or None)


def resolve_type(stem: str, root: str, types: set[str], bindings: dict[str, Binding]) -> tuple[Binding | None, str]:
    """The type of a config file and, when there is none, why."""
    if stem in bindings:
        binding = bindings[stem]
        if binding.type_name in types:
            return binding, ""
        return None, f"bound to '{binding.type_name}', which the schema does not have"
    if stem in types:
        return Binding(stem), ""
    if root in types:
        return Binding(root), ""
    return None, f"no type named '{stem}' or '{root}': read by hand"


def convert_config_dir(schema: dict[str, Any], config_dir: Path, out_dir: Path, bindings: dict[str, Binding] | None = None) -> list[FileResult]:
    """One XSD per covered `<config_dir>/<Stem>.xml` in `out_dir`; every file is in the answer, covered or not, in the order of the names."""
    check_version(schema)
    bindings = bindings or {}
    types = {entry["name"] for entry in schema.get("types", [])}
    out_dir.mkdir(parents=True, exist_ok=True)
    results: list[FileResult] = []
    for path in sorted(config_dir.glob(f"*{CONFIG_EXTENSION}")):
        try:
            document = ET.parse(path).getroot()
        except ET.ParseError as error:
            results.append(FileResult(path.stem, None, None, f"does not parse: {error}"))
            continue
        root = document.tag
        binding, reason = resolve_type(path.stem, root, types, bindings)
        if binding is None:
            results.append(FileResult(path.stem, root, None, reason))
            continue
        target = out_dir / f"{path.stem}{XSD_EXTENSION}"
        target.write_text(build_xsd(schema, binding.type_name, root, binding.wrapper, child_element_names(document)), encoding="utf-8")
        results.append(FileResult(path.stem, root, binding.type_name, "", target))
    return results


def vscode_settings(results: list[FileResult], config_dir: Path) -> str:
    """The `xml.fileAssociations` block of the VS Code XML extension (Red Hat's `redhat.vscode-xml`) for the covered files."""
    associations = [{"pattern": f"**/{config_dir.resolve().name}/{result.stem}{CONFIG_EXTENSION}", "systemId": str(result.xsd.resolve())} for result in results if result.xsd is not None]
    return '"xml.fileAssociations": ' + json.dumps(associations, indent=2)


def find_xmllint() -> str | None:
    return shutil.which(XMLLINT)


def validate_with_xmllint(xsd: Path, xml: Path) -> list[str]:
    """The lines xmllint reports for `xml` against `xsd`; empty when it is valid. xmllint has to exist (find_xmllint)."""
    process = subprocess.run([XMLLINT, "--noout", "--schema", str(xsd), str(xml)], capture_output=True, text=True, check=False)
    if process.returncode == 0:
        return []
    lines = [line for line in process.stderr.splitlines() if line.strip() and not line.endswith(XMLLINT_SUMMARY_ENDINGS)]
    return lines or [f"{XMLLINT} exited with {process.returncode}"]


def check_files(results: list[FileResult], config_dir: Path) -> dict[str, list[str]]:
    """The findings of every covered file, by stem (only the files that have some)."""
    findings: dict[str, list[str]] = {}
    for result in results:
        if result.xsd is None:
            continue
        lines = validate_with_xmllint(result.xsd, config_dir / f"{result.stem}{CONFIG_EXTENSION}")
        if lines:
            findings[result.stem] = lines[:XMLLINT_ERROR_LIMIT]
    return findings


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("schema", type=Path, help="the JSON of the `schema` method (export_schema.py writes it)")
    parser.add_argument("--config-dir", type=Path, required=True, help="the folder of the config files, e.g. config")
    parser.add_argument("--out-dir", type=Path, required=True, help="where the .xsd files go")
    parser.add_argument("--bind", action="append", default=[], metavar="Stem=Type[@element]", help="the type of a file whose stem is not a type's name")
    parser.add_argument("--vscode-settings", action="store_true", help="print the xml.fileAssociations block for VS Code")
    parser.add_argument("--check", action="store_true", help=f"validate every covered file with {XMLLINT} (exit 1 on a finding, 77 without {XMLLINT})")
    args = parser.parse_args()

    try:
        bindings = dict(parse_binding(text) for text in args.bind)
    except ValueError as error:
        parser.error(str(error))
    try:
        schema = json.loads(args.schema.read_text(encoding="utf-8"))
        results = convert_config_dir(schema, args.config_dir, args.out_dir, bindings)
    except (OSError, ValueError, SchemaError) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_BAD_USAGE

    covered = [result for result in results if result.xsd is not None]
    for result in results:
        print(f"covered {result.stem}.xml: {result.type_name} -> {result.xsd}" if result.xsd else f"not covered {result.stem}.xml: {result.reason}")
    print(f"covered {len(covered)}, not covered {len(results) - len(covered)}")
    if args.vscode_settings:
        print(vscode_settings(results, args.config_dir))
    if args.check:
        if find_xmllint() is None:
            print(f"SKIPPED: {XMLLINT} is not on PATH")
            return EXIT_SKIPPED
        findings = check_files(results, args.config_dir)
        for stem, lines in findings.items():
            print(f"INVALID {stem}.xml:\n  " + "\n  ".join(lines))
        return EXIT_FAILED if findings else EXIT_PASSED
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
