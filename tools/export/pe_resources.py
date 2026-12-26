"""The name, the version and the icon of a built 64-bit Windows executable, written into the file itself on any host, with no tool of
a compiler. Standard library only.

The resources are read out of the file, the version and the icon replaced, and the whole tree written into a new section at the end
of the image: a linker puts `.reloc` behind `.rsrc`, so a tree that grew in place would move what is behind it. The output depends on
the input alone (sorted entries, no time stamps), so an exporter written in C++ can be held to the same bytes.
"""

from __future__ import annotations

import struct
from collections.abc import Callable, Iterable
from dataclasses import dataclass
from pathlib import Path

from package_desktop import PackageError
from pe_imports import COFF_HEADER, DIRECTORY, DOS_MAGIC, PE_OFFSET_AT, PE_SIGNATURE, SECTION_HEADER

PE32_PLUS_MAGIC = 0x20B
# In the COFF header, and in the optional header of PE32+
SECTION_COUNT_AT = 2
SECTION_ALIGNMENT_AT = 32  # the file alignment follows it
SIZE_OF_IMAGE_AT = 56
SIZE_OF_HEADERS_AT = 60
CHECKSUM_AT = 64
DIRECTORY_COUNT_AT = 108  # the data directories follow the count
RESOURCE_DIRECTORY = 2
CERTIFICATE_DIRECTORY = 4

# The resource tree: a directory is its header and its entries, a leaf is a data entry that points at the bytes
RESOURCE_HEADER = struct.Struct("<IIHHHH")  # the last two fields count the named entries and the numbered ones
RESOURCE_ENTRY = struct.Struct("<II")  # the id or the name, the directory or the data entry
DATA_ENTRY = struct.Struct("<IIII")  # the RVA of the bytes, their size, the code page, a reserved word
STRING_LENGTH = struct.Struct("<H")  # in UTF-16 units, which follow it
# Set in a resource entry: the rest is the offset of a name or of a directory
OFFSET_FLAG = 0x80000000
TREE_DEPTH = 3  # type, name, language
DATA_BOUNDARY = 8

SECTION_NAME = b".rsrc"
# What the section of the old tree is renamed to, so that a reader that goes by names finds the new one
OLD_SECTION_NAME = b".oldrsrc"
READABLE_DATA = 0x40000040  # initialized data that can be read

RT_ICON = 3
RT_GROUP_ICON = 14
RT_VERSION = 16
US_ENGLISH = 0x409
UNICODE_CODE_PAGE = 1200

# VS_FIXEDFILEINFO with the values of cmake/BagiWindowsResource.cmake
FIXED_INFO = struct.Struct("<13I")
FIXED_INFO_SIGNATURE = 0xFEEF04BD
FIXED_INFO_LAYOUT = 0x00010000
FILE_FLAGS_MASK = 0x3F
WINDOWS_NT = 0x40004
APPLICATION = 1

ICON_HEADER = struct.Struct("<HHH")  # reserved, the type, the count of images
ICON_TYPE = 1
ICON_ENTRY = struct.Struct("<BBBBHHII")  # width, height, colours, reserved, planes, bits per pixel, size, offset in the file
GROUP_ENTRY = struct.Struct("<BBBBHHIH")  # the same, with the id of the image's resource in place of the offset

# A resource id or the UTF-16 units of a name
Key = int | tuple[int, ...]


@dataclass(frozen=True)
class Leaf:
    data: bytes
    code_page: int = 0


Tree = dict[Key, "Tree | Leaf"]


def _aligned(value: int, boundary: int) -> int:
    return (value + boundary - 1) // boundary * boundary


def icon_images(data: bytes) -> list[tuple[tuple[int, ...], bytes]]:
    """Per image of an .ico file: the fields of its directory entry before the size, and the image. ValueError for what is none."""
    if len(data) < ICON_HEADER.size:
        raise ValueError("no .ico file")
    reserved, kind, count = ICON_HEADER.unpack_from(data)
    images_start = ICON_HEADER.size + count * ICON_ENTRY.size
    if reserved != 0 or kind != ICON_TYPE or count == 0 or images_start > len(data):
        raise ValueError("no .ico file")
    images = []
    for index in range(count):
        *fields, size, offset = ICON_ENTRY.unpack_from(data, ICON_HEADER.size + index * ICON_ENTRY.size)
        if size == 0 or offset < images_start or offset + size > len(data):
            raise ValueError(f"image {index + 1} of the .ico file lies outside of it")
        images.append((tuple(fields), data[offset:offset + size]))
    return images


def _block(key: str, *, value: bytes = b"", value_length: int = 0, text: bool = True, children: Iterable[bytes] = ()) -> bytes:
    """One block of a VERSIONINFO: its length, the length of its value, whether that is text, the key, then the value and the
    children, each on a boundary of 4 bytes."""
    block = bytearray(struct.pack("<HHH", 0, value_length, int(text)) + f"{key}\0".encode("utf-16-le"))
    for part in (value, *children):
        if part:
            block += bytes(_aligned(len(block), 4) - len(block)) + part
    struct.pack_into("<H", block, 0, len(block))
    return bytes(block)


def _version_info(name: str, version: str) -> bytes:
    parts = version.split(".")
    if len(parts) != 3 or not all(part.isascii() and part.isdigit() and int(part) <= 0xFFFF for part in parts):
        raise ValueError(f"the version must be x.y.z: {version!r}")
    major, minor, patch = (int(part) for part in parts)
    high, low = major << 16 | minor, patch << 16
    fixed = FIXED_INFO.pack(FIXED_INFO_SIGNATURE, FIXED_INFO_LAYOUT, high, low, high, low, FILE_FLAGS_MASK, 0, WINDOWS_NT,
                            APPLICATION, 0, 0, 0)
    strings = (("FileDescription", name), ("FileVersion", version), ("InternalName", name), ("OriginalFilename", f"{name}.exe"),
               ("ProductName", name), ("ProductVersion", version))
    entries = [_block(key, value=f"{text}\0".encode("utf-16-le"), value_length=len(f"{text}\0".encode("utf-16-le")) // 2)
               for key, text in strings]
    table = _block(f"{US_ENGLISH:04X}{UNICODE_CODE_PAGE:04X}", children=entries)
    translation = struct.pack("<HH", US_ENGLISH, UNICODE_CODE_PAGE)
    variable = _block("Translation", value=translation, value_length=len(translation), text=False)
    return _block("VS_VERSION_INFO", value=fixed, value_length=len(fixed), text=False,
                  children=(_block("StringFileInfo", children=[table]), _block("VarFileInfo", children=[variable])))


def _brand_tree(tree: Tree, name: str, version: str, icon: bytes | None) -> None:
    tree[RT_VERSION] = {1: {US_ENGLISH: Leaf(_version_info(name, version))}}
    if icon is None:
        return
    images = icon_images(icon)
    tree[RT_ICON] = {number: {US_ENGLISH: Leaf(image)} for number, (_, image) in enumerate(images, 1)}
    group = ICON_HEADER.pack(0, ICON_TYPE, len(images)) + b"".join(
        GROUP_ENTRY.pack(*fields, len(image), number) for number, (fields, image) in enumerate(images, 1))
    # Explorer shows the group with the lowest id
    tree[RT_GROUP_ICON] = {1: {US_ENGLISH: Leaf(group)}}


def _read_tree(read: Callable[[int, int], bytes], root: int, offset: int, depth: int, seen: set[int]) -> Tree:
    """The directory at `offset` of the tree that starts at the RVA `root`; `read` gives the bytes at an RVA."""
    if depth > TREE_DEPTH or offset in seen:
        raise ValueError("the resource tree loops or is deeper than type, name and language")
    seen.add(offset)
    *_, named, numbered = RESOURCE_HEADER.unpack(read(root + offset, RESOURCE_HEADER.size))
    tree: Tree = {}
    for index in range(named + numbered):
        entry = root + offset + RESOURCE_HEADER.size + index * RESOURCE_ENTRY.size
        key, target = RESOURCE_ENTRY.unpack(read(entry, RESOURCE_ENTRY.size))
        if key & OFFSET_FLAG:
            name_at = root + (key ^ OFFSET_FLAG)
            (length,) = STRING_LENGTH.unpack(read(name_at, STRING_LENGTH.size))
            key = struct.unpack(f"<{length}H", read(name_at + STRING_LENGTH.size, length * 2))
        if target & OFFSET_FLAG:
            tree[key] = _read_tree(read, root, target ^ OFFSET_FLAG, depth + 1, seen)
        else:
            rva, size, code_page, _ = DATA_ENTRY.unpack(read(root + target, DATA_ENTRY.size))
            tree[key] = Leaf(read(rva, size), code_page)
    return tree


def _sorted_entries(tree: Tree) -> list[tuple[Key, Tree | Leaf]]:
    # The loader searches a directory by halves: the names come first, then the ids, both ascending
    return sorted(tree.items(), key=lambda entry: (isinstance(entry[0], int), entry[0]))


def _tree_bytes(tree: Tree, rva: int) -> bytes:
    """`tree` as the content of a section at `rva`: the directories level by level, the names, the data entries, then the data."""
    directories = [tree]
    names: list[tuple[int, ...]] = []
    leaves: list[Leaf] = []
    for directory in directories:  # grows while it is walked
        for key, node in _sorted_entries(directory):
            if isinstance(key, tuple):
                names.append(key)
            (directories if isinstance(node, dict) else leaves).append(node)

    directory_offsets = []
    end = 0
    for directory in directories:
        directory_offsets.append(end)
        end += RESOURCE_HEADER.size + len(directory) * RESOURCE_ENTRY.size
    name_offsets = []
    for name in names:
        name_offsets.append(end)
        end += STRING_LENGTH.size + len(name) * 2
    data_entries = _aligned(end, 4)
    end = data_entries + len(leaves) * DATA_ENTRY.size
    data_offsets = []
    for leaf in leaves:
        data_offsets.append(_aligned(end, DATA_BOUNDARY))
        end = data_offsets[-1] + len(leaf.data)

    content = bytearray(end)
    next_directory = iter(directory_offsets[1:])  # the root is first and nothing points at it
    next_name = iter(name_offsets)
    next_entry = iter(range(data_entries, data_entries + len(leaves) * DATA_ENTRY.size, DATA_ENTRY.size))
    for offset, directory in zip(directory_offsets, directories):
        named = sum(isinstance(key, tuple) for key in directory)
        RESOURCE_HEADER.pack_into(content, offset, 0, 0, 0, 0, named, len(directory) - named)
        for index, (key, node) in enumerate(_sorted_entries(directory)):
            identifier = next(next_name) | OFFSET_FLAG if isinstance(key, tuple) else key
            target = next(next_directory) | OFFSET_FLAG if isinstance(node, dict) else next(next_entry)
            RESOURCE_ENTRY.pack_into(content, offset + RESOURCE_HEADER.size + index * RESOURCE_ENTRY.size, identifier, target)
    for offset, name in zip(name_offsets, names):
        struct.pack_into(f"<H{len(name)}H", content, offset, len(name), *name)
    for index, (leaf, offset) in enumerate(zip(leaves, data_offsets)):
        DATA_ENTRY.pack_into(content, data_entries + index * DATA_ENTRY.size, rva + offset, len(leaf.data), leaf.code_page, 0)
        content[offset:offset + len(leaf.data)] = leaf.data
    return bytes(content)


def _branded(data: bytes, name: str, version: str, icon: bytes | None) -> bytes:
    if not data.startswith(DOS_MAGIC):
        raise ValueError("no MZ header")
    (signature,) = struct.unpack_from("<I", data, PE_OFFSET_AT)
    if data[signature:signature + len(PE_SIGNATURE)] != PE_SIGNATURE:
        raise ValueError("no PE signature")
    coff = signature + len(PE_SIGNATURE)
    _, section_count, _, _, _, optional_size, _ = COFF_HEADER.unpack_from(data, coff)
    optional = coff + COFF_HEADER.size
    (magic,) = struct.unpack_from("<H", data, optional)
    if magic != PE32_PLUS_MAGIC:
        raise ValueError("not a 64-bit executable (PE32+)")
    section_alignment, file_alignment = struct.unpack_from("<II", data, optional + SECTION_ALIGNMENT_AT)
    if not section_alignment or not file_alignment:
        raise ValueError("an alignment of zero")
    (size_of_headers,) = struct.unpack_from("<I", data, optional + SIZE_OF_HEADERS_AT)
    (directory_count,) = struct.unpack_from("<I", data, optional + DIRECTORY_COUNT_AT)

    def directory_at(index: int) -> int:
        return optional + DIRECTORY_COUNT_AT + 4 + index * DIRECTORY.size

    def directory(index: int) -> tuple[int, int]:
        return DIRECTORY.unpack_from(data, directory_at(index)) if index < directory_count else (0, 0)

    if any(directory(CERTIFICATE_DIRECTORY)):
        raise ValueError("it is signed, and a change would break the signature")
    resource_rva, resource_size = directory(RESOURCE_DIRECTORY)
    if not resource_rva or not resource_size:
        raise ValueError("it has no resource directory")

    table = optional + optional_size
    headers = [table + index * SECTION_HEADER.size for index in range(section_count)]
    sections = [SECTION_HEADER.unpack_from(data, header) for header in headers]
    new_header = table + section_count * SECTION_HEADER.size
    first_data = min((raw_offset for _, _, _, raw_size, raw_offset, *_ in sections if raw_size), default=size_of_headers)
    # Bytes that are not zero there belong to something else, such as a table of bound imports
    if new_header + SECTION_HEADER.size > min(size_of_headers, first_data) or any(data[new_header:new_header + SECTION_HEADER.size]):
        raise ValueError("no room for one more section header")
    if len(data) != max((raw_offset + raw_size for _, _, _, raw_size, raw_offset, *_ in sections), default=0):
        raise ValueError("the file does not end with its last section: it has data past it, or is cut short")

    def read(rva: int, size: int) -> bytes:
        for _, _, address, raw_size, raw_offset, *_ in sections:
            if address <= rva and rva + size <= address + raw_size:
                return data[raw_offset + rva - address:raw_offset + rva - address + size]
        raise ValueError(f"the resources point at {rva:#x}, which is in no section of the file")

    tree = _read_tree(read, resource_rva, 0, 1, set())
    _brand_tree(tree, name, version, icon)

    # The loader takes sections that follow each other in memory with no gap
    _, virtual_size, address, raw_size, *_ = max(sections, key=lambda section: section[2])
    new_address = _aligned(address + (virtual_size or raw_size), section_alignment)
    content = _tree_bytes(tree, new_address)
    image = bytearray(data)
    image += bytes(_aligned(len(image), file_alignment) - len(image))
    new_offset = len(image)
    image += content + bytes(_aligned(len(content), file_alignment) - len(content))

    for header, (section_name, *_) in zip(headers, sections):
        if section_name.rstrip(b"\0") == SECTION_NAME:
            struct.pack_into("8s", image, header, OLD_SECTION_NAME)
    SECTION_HEADER.pack_into(image, new_header, SECTION_NAME, len(content), new_address, _aligned(len(content), file_alignment),
                             new_offset, 0, 0, 0, 0, READABLE_DATA)
    struct.pack_into("<H", image, coff + SECTION_COUNT_AT, section_count + 1)
    struct.pack_into("<I", image, optional + SIZE_OF_IMAGE_AT, _aligned(new_address + len(content), section_alignment))
    # Windows checks the sum of drivers and system libraries only
    struct.pack_into("<I", image, optional + CHECKSUM_AT, 0)
    DIRECTORY.pack_into(image, directory_at(RESOURCE_DIRECTORY), new_address, len(content))
    return bytes(image)


def brand(executable: Path, *, name: str, version: str, icon: bytes | None) -> None:
    """Rewrites `executable`, the caller's own copy, so that Windows shows `name` and `version` (`x.y.z`) for it and, with `icon`
    (the bytes of an .ico file), that icon. Every other resource stays. PackageError, with the file as it was, for a file that cannot
    be rewritten: not a 64-bit executable, signed, without resources, with data past its sections or no room for another one."""
    try:
        executable.write_bytes(_branded(executable.read_bytes(), name, version, icon))
    except (OSError, struct.error, ValueError) as error:
        raise PackageError(f"cannot write the name and the icon of {executable}: {error}") from error
