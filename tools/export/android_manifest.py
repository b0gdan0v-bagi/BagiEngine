"""The binary manifest of an APK, rewritten with no aapt2: what a project's APK takes over the manifest the ready Android player was
linked with. Standard library only.

The file is a tree of chunks: a pool with every string, the map that gives the first strings of the pool their Android resource ids
(the names of the `android:` attributes), the namespaces and the elements. `read` makes a model of it and `write` a file anew. Two
things Android does not check and gets wrong without a word: the names with a resource id come first in the pool, in the order of the
map, and the attributes of an element are ordered by resource id, which the system searches them by. A chunk, a style or a shape that
aapt2 does not write for a manifest is refused."""

from __future__ import annotations

import dataclasses
import struct
import sys
from collections.abc import Iterator
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "mobile"))

import android_apk  # noqa: E402
import app_permissions  # noqa: E402
from package_desktop import PackageError  # noqa: E402

ANDROID_NAMESPACE = "http://schemas.android.com/apk/res/android"

# Types of chunks (frameworks/base ResourceTypes.h)
XML_CHUNK = 0x0003
STRING_POOL_CHUNK = 0x0001
RESOURCE_MAP_CHUNK = 0x0180
START_NAMESPACE_CHUNK = 0x0100
END_NAMESPACE_CHUNK = 0x0101
START_ELEMENT_CHUNK = 0x0102
END_ELEMENT_CHUNK = 0x0103

CHUNK_HEADER = struct.Struct("<HHI")
# Strings, styles, flags, where the strings and the styles start
POOL_HEADER = struct.Struct("<IIIII")
UTF8_POOL_FLAG = 0x100
# After the chunk header of a node: line and comment
NODE = struct.Struct("<II")
NODE_HEADER_BYTES = CHUNK_HEADER.size + NODE.size
# Namespace and name of an element, or prefix and URI of a namespace
PAIR = struct.Struct("<II")
# Where the attributes start, the size of one, their count and the 1-based places of id, class and style
ELEMENT_HEADER = struct.Struct("<HHHHHH")
# Namespace, name, the text as written; then the typed value: its size, a zero, the type and the data
ATTRIBUTE = struct.Struct("<IIIHBBI")
TYPED_VALUE_BYTES = 8
NO_STRING = 0xFFFFFFFF

TYPE_STRING = 0x03
TYPE_INT_DEC = 0x10
TYPE_INT_HEX = 0x11
TYPE_INT_BOOLEAN = 0x12
TRUE = 0xFFFFFFFF

# The resource ids of the android: attributes that are written here
NAME_ID = 0x01010003
LABEL_ID = 0x01010001
SCREEN_ORIENTATION_ID = 0x0101001E
VERSION_CODE_ID = 0x0101021B
VERSION_NAME_ID = 0x0101021C
MAX_SDK_VERSION_ID = 0x01010271
REQUIRED_ID = 0x0101028E
PERMISSION_FLAGS_ID = 0x01010644
NEVER_FOR_LOCATION = 0x00010000
# The values of android:screenOrientation, by the names android_apk.ORIENTATIONS gives
SCREEN_ORIENTATIONS = {"sensorLandscape": 6, "sensorPortrait": 7, "fullSensor": 10}

# A length of a UTF-8 pool takes one or two bytes, of a UTF-16 pool one or two units
MAX_UTF8_LENGTH = 0x7FFF
MAX_UTF16_LENGTH = 0x7FFFFFFF


@dataclasses.dataclass
class Attribute:
    namespace: str | None
    name: str
    resource_id: int | None
    type: int
    value: int | str  # str for TYPE_STRING
    raw: str | None  # the text the manifest had, None where aapt2 keeps only the value


@dataclasses.dataclass
class Element:
    name: str
    line: int
    namespace: str | None = None
    attributes: list[Attribute] = dataclasses.field(default_factory=list)
    children: list[Element] = dataclasses.field(default_factory=list)
    comment: str | None = None
    end_line: int = 0

    def attribute(self, name: str, namespace: str | None = ANDROID_NAMESPACE) -> Attribute | None:
        return next((found for found in self.attributes if found.name == name and found.namespace == namespace), None)

    def named(self, name: str) -> list[Element]:
        return [child for child in self.children if child.name == name]


@dataclasses.dataclass
class Namespace:
    prefix: str
    uri: str
    line: int


@dataclasses.dataclass
class Manifest:
    utf8: bool  # the encoding of the string pool
    namespaces: list[Namespace]
    root: Element


# --- reading -----------------------------------------------------------------------------------------------


def _utf8_length(data: bytes, at: int) -> tuple[int, int]:
    first = data[at]
    if first & 0x80:
        return ((first & 0x7F) << 8) | data[at + 1], at + 2
    return first, at + 1


def _utf16_length(data: bytes, at: int) -> tuple[int, int]:
    first = struct.unpack_from("<H", data, at)[0]
    if first & 0x8000:
        return ((first & 0x7FFF) << 16) | struct.unpack_from("<H", data, at + 2)[0], at + 4
    return first, at + 2


def _joined_surrogates(text: str) -> str:
    return text.encode("utf-16-le", "surrogatepass").decode("utf-16-le", "surrogatepass")


def _read_pool(chunk: bytes) -> tuple[list[str], bool]:
    count, styles, flags, strings_at, _ = POOL_HEADER.unpack_from(chunk, CHUNK_HEADER.size)
    if styles:
        raise ValueError("its strings have styles")
    utf8 = bool(flags & UTF8_POOL_FLAG)
    offsets = struct.unpack_from(f"<{count}I", chunk, CHUNK_HEADER.size + POOL_HEADER.size)
    strings = []
    for offset in offsets:
        at = strings_at + offset
        if utf8:
            _, at = _utf8_length(chunk, at)
            size, at = _utf8_length(chunk, at)
        else:
            units, at = _utf16_length(chunk, at)
            size = units * 2
        if at + size > len(chunk):
            raise ValueError("a string goes beyond the pool")
        data = chunk[at:at + size]
        # Android writes a character beyond the first 64 K as two surrogates of UTF-8 each
        strings.append(_joined_surrogates(data.decode("utf-8", "surrogatepass")) if utf8 else data.decode("utf-16-le", "surrogatepass"))
    return strings, utf8


def _chunks(data: bytes, at: int, end: int) -> Iterator[tuple[int, bytes]]:
    while at < end:
        kind, header_size, size = CHUNK_HEADER.unpack_from(data, at)
        if header_size < CHUNK_HEADER.size or size < header_size or at + size > end:
            raise ValueError(f"the chunk at {at} has a wrong size")
        yield kind, data[at:at + size]
        at += size


def _read_attributes(chunk: bytes, strings: list[str], ids: list[int]) -> list[Attribute]:
    start, size, count, *_ = ELEMENT_HEADER.unpack_from(chunk, NODE_HEADER_BYTES + PAIR.size)
    if size != ATTRIBUTE.size:
        raise ValueError(f"an attribute of {size} bytes")
    attributes = []
    for index in range(count):
        namespace, name, raw, _, _, kind, data = ATTRIBUTE.unpack_from(chunk, NODE_HEADER_BYTES + start + index * size)
        attributes.append(Attribute(None if namespace == NO_STRING else strings[namespace], strings[name],
                                    ids[name] if name < len(ids) else None, kind, strings[data] if kind == TYPE_STRING else data,
                                    None if raw == NO_STRING else strings[raw]))
    return attributes


def _parse(data: bytes) -> Manifest:
    kind, header_size, size = CHUNK_HEADER.unpack_from(data, 0)
    if kind != XML_CHUNK or size != len(data):
        raise ValueError("it is no binary XML")
    strings: list[str] = []
    utf8 = False
    ids: list[int] = []
    namespaces: list[Namespace] = []
    open_elements: list[Element] = []
    root = None
    for kind, chunk in _chunks(data, header_size, size):
        if kind == STRING_POOL_CHUNK:
            strings, utf8 = _read_pool(chunk)
        elif kind == RESOURCE_MAP_CHUNK:
            ids = list(struct.unpack_from(f"<{(len(chunk) - CHUNK_HEADER.size) // 4}I", chunk, CHUNK_HEADER.size))
        elif kind == START_NAMESPACE_CHUNK:
            if open_elements or root:
                raise ValueError("a namespace starts inside the manifest")
            line, _ = NODE.unpack_from(chunk, CHUNK_HEADER.size)
            prefix, uri = PAIR.unpack_from(chunk, NODE_HEADER_BYTES)
            namespaces.append(Namespace(strings[prefix], strings[uri], line))
        elif kind == START_ELEMENT_CHUNK:
            line, comment = NODE.unpack_from(chunk, CHUNK_HEADER.size)
            namespace, name = PAIR.unpack_from(chunk, NODE_HEADER_BYTES)
            element = Element(strings[name], line, None if namespace == NO_STRING else strings[namespace],
                              _read_attributes(chunk, strings, ids), comment=None if comment == NO_STRING else strings[comment])
            if open_elements:
                open_elements[-1].children.append(element)
            elif root:
                raise ValueError("it has two root elements")
            else:
                root = element
            open_elements.append(element)
        elif kind == END_ELEMENT_CHUNK:
            open_elements.pop().end_line = NODE.unpack_from(chunk, CHUNK_HEADER.size)[0]
        elif kind != END_NAMESPACE_CHUNK:
            raise ValueError(f"a chunk of type {kind:#06x}")
    if root is None or open_elements:
        raise ValueError("its root element is missing or not closed")
    return Manifest(utf8, namespaces, root)


def read(data: bytes) -> Manifest:
    """The model of the binary manifest `data`; PackageError for what is none or has what is not read."""
    try:
        return _parse(data)
    except (struct.error, IndexError, ValueError) as error:  # ValueError covers the decoding of a string
        raise PackageError(f"the binary manifest cannot be read: {error}") from error


# --- writing -----------------------------------------------------------------------------------------------


class _Pool:
    """The strings of a file. The names with a resource id are apart from the same text used otherwise: the system takes the id of
    a name from its place in the pool."""

    def __init__(self, names: list[tuple[int, str]]):
        self.strings = [name for _, name in names]
        self.ids = [resource_id for resource_id, _ in names]
        self._names = {pair: index for index, pair in enumerate(names)}
        self._texts: dict[str, int] = {}

    def text(self, value: str | None) -> int:
        if value is None:
            return NO_STRING
        if value not in self._texts:
            self._texts[value] = len(self.strings)
            self.strings.append(value)
        return self._texts[value]

    def name(self, attribute: Attribute) -> int:
        if attribute.resource_id is None:
            return self.text(attribute.name)
        return self._names[(attribute.resource_id, attribute.name)]


def _chunk(kind: int, header_size: int, body: bytes) -> bytes:
    return CHUNK_HEADER.pack(kind, header_size, CHUNK_HEADER.size + len(body)) + body


def _packed_utf8_length(length: int) -> bytes:
    if length > MAX_UTF8_LENGTH:
        raise PackageError(f"a text of the manifest is too long: {length}")
    return bytes((0x80 | (length >> 8), length & 0xFF)) if length > 0x7F else bytes((length,))


def _packed_string(text: str, utf8: bool) -> bytes:
    units = text.encode("utf-16-le", "surrogatepass")
    count = len(units) // 2
    if utf8:
        data = "".join(chr(unit) for (unit,) in struct.iter_unpack("<H", units)).encode("utf-8", "surrogatepass")
        return _packed_utf8_length(count) + _packed_utf8_length(len(data)) + data + b"\0"
    if count > MAX_UTF16_LENGTH:
        raise PackageError(f"a text of the manifest is too long: {count}")
    length = struct.pack("<HH", 0x8000 | (count >> 16), count & 0xFFFF) if count > 0x7FFF else struct.pack("<H", count)
    return length + units + b"\0\0"


def _pool_chunk(strings: list[str], utf8: bool) -> bytes:
    offsets = []
    data = bytearray()
    for text in strings:
        offsets.append(len(data))
        data += _packed_string(text, utf8)
    data += bytes(-len(data) % 4)
    header_size = CHUNK_HEADER.size + POOL_HEADER.size
    header = POOL_HEADER.pack(len(strings), 0, UTF8_POOL_FLAG if utf8 else 0, header_size + 4 * len(strings), 0)
    return _chunk(STRING_POOL_CHUNK, header_size, header + struct.pack(f"<{len(offsets)}I", *offsets) + bytes(data))


def _node_chunk(kind: int, line: int, comment: int, body: bytes) -> bytes:
    return _chunk(kind, NODE_HEADER_BYTES, NODE.pack(line, comment) + body)


def _all_elements(element: Element) -> Iterator[Element]:
    yield element
    for child in element.children:
        yield from _all_elements(child)


def _sorted_attributes(element: Element) -> list[Attribute]:
    """By resource id, those without one behind, in the order they have."""
    return sorted(element.attributes, key=lambda found: (found.resource_id is None, found.resource_id or 0))


def _element_chunks(element: Element, pool: _Pool) -> bytes:
    attributes = _sorted_attributes(element)
    places = [next((place for place, found in enumerate(attributes, 1) if (found.namespace, found.name) == wanted), 0)
              for wanted in ((ANDROID_NAMESPACE, "id"), (None, "class"), (None, "style"))]
    namespace, name = pool.text(element.namespace), pool.text(element.name)
    comment = pool.text(element.comment)
    body = PAIR.pack(namespace, name) + ELEMENT_HEADER.pack(ELEMENT_HEADER.size + PAIR.size, ATTRIBUTE.size, len(attributes), *places)
    for attribute in attributes:
        namespace_index, name_index = pool.text(attribute.namespace), pool.name(attribute)
        raw = pool.text(attribute.raw)
        value = pool.text(attribute.value) if attribute.type == TYPE_STRING else attribute.value
        body += ATTRIBUTE.pack(namespace_index, name_index, raw, TYPED_VALUE_BYTES, 0, attribute.type, value)
    children = b"".join(_element_chunks(child, pool) for child in element.children)
    return (_node_chunk(START_ELEMENT_CHUNK, element.line, comment, body) + children
            + _node_chunk(END_ELEMENT_CHUNK, element.end_line, NO_STRING, PAIR.pack(namespace, name)))


def write(manifest: Manifest) -> bytes:
    """The binary XML of the model."""
    names = sorted({(attribute.resource_id, attribute.name) for element in _all_elements(manifest.root)
                    for attribute in element.attributes if attribute.resource_id is not None})
    pool = _Pool(names)
    namespaces = [(namespace.line, PAIR.pack(pool.text(namespace.prefix), pool.text(namespace.uri)))
                  for namespace in manifest.namespaces]
    nodes = b"".join(_node_chunk(START_NAMESPACE_CHUNK, line, NO_STRING, pair) for line, pair in namespaces)
    nodes += _element_chunks(manifest.root, pool)
    nodes += b"".join(_node_chunk(END_NAMESPACE_CHUNK, line, NO_STRING, pair) for line, pair in reversed(namespaces))
    resource_map = _chunk(RESOURCE_MAP_CHUNK, CHUNK_HEADER.size, struct.pack(f"<{len(pool.ids)}I", *pool.ids))
    body = _pool_chunk(pool.strings, manifest.utf8) + resource_map + nodes
    return _chunk(XML_CHUNK, CHUNK_HEADER.size, body)


# --- a project's manifest ----------------------------------------------------------------------------------


def _android(name: str, resource_id: int, kind: int, value: int | str) -> Attribute:
    return Attribute(ANDROID_NAMESPACE, name, resource_id, kind, value, value if kind == TYPE_STRING else None)


def _replace(element: Element, name: str, attribute: Attribute, namespace: str | None = ANDROID_NAMESPACE) -> None:
    found = element.attribute(name, namespace)
    if found is None:
        raise PackageError(f"the manifest of the Android player has no {name} in <{element.name}>")
    element.attributes[element.attributes.index(found)] = attribute


def _declared(declarations: app_permissions.Declarations, line: int) -> list[Element]:
    """The elements android_apk.manifest_text writes for the app's permissions.json, in its order."""
    elements = [Element("uses-feature", line, end_line=line, attributes=[
        _android("name", NAME_ID, TYPE_STRING, feature.name),
        _android("required", REQUIRED_ID, TYPE_INT_BOOLEAN, TRUE if feature.required else 0)])
                for feature in declarations.features]
    for permission in declarations.permissions:
        attributes = [_android("name", NAME_ID, TYPE_STRING, permission.name)]
        if permission.max_sdk is not None:
            attributes.append(_android("maxSdkVersion", MAX_SDK_VERSION_ID, TYPE_INT_DEC, permission.max_sdk))
        if permission.never_for_location:
            attributes.append(_android("usesPermissionFlags", PERMISSION_FLAGS_ID, TYPE_INT_HEX, NEVER_FOR_LOCATION))
        elements.append(Element("uses-permission", line, end_line=line, attributes=attributes))
    return elements


def rewrite(data: bytes, *, package: str, version_code: int, version_name: str, orientation: str, label: str,
            declarations: app_permissions.Declarations = app_permissions.Declarations()) -> bytes:
    """The binary manifest `data` of the Android player as the manifest of a project's APK. `orientation` is a key of
    android_apk.ORIENTATIONS. The label becomes the text itself in place of the player's string resource. The package of the
    resource table is left as it is, as `aapt2 --rename-manifest-package` leaves it. PackageError for a manifest without what is
    rewritten."""
    if not android_apk.PACKAGE_PATTERN.fullmatch(package):
        raise PackageError(f"'{package}' is not an Android package name (two or more dot-separated names)")
    manifest = read(data)
    root = manifest.root
    applications = root.named("application")
    if root.name != "manifest" or len(applications) != 1 or not applications[0].named("activity"):
        raise PackageError("the manifest of the Android player has no application with an activity")
    application = applications[0]
    package_name = Attribute(None, "package", None, TYPE_STRING, package, package)
    _replace(root, "package", package_name, namespace=None)
    _replace(root, "versionCode", _android("versionCode", VERSION_CODE_ID, TYPE_INT_DEC, version_code))
    _replace(root, "versionName", _android("versionName", VERSION_NAME_ID, TYPE_STRING, version_name))
    screen = SCREEN_ORIENTATIONS[android_apk.ORIENTATIONS[orientation]]
    _replace(application, "label", _android("label", LABEL_ID, TYPE_STRING, label))
    for activity in application.named("activity"):
        _replace(activity, "label", _android("label", LABEL_ID, TYPE_STRING, label))
        _replace(activity, "screenOrientation", _android("screenOrientation", SCREEN_ORIENTATION_ID, TYPE_INT_DEC, screen))
    place = root.children.index(application)
    root.children[place:place] = _declared(declarations, application.line)
    return write(manifest)
