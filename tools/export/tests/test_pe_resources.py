"""The name, the version and the icon written into an executable, on small files built here: what is read back, what stays, what is
refused."""

import struct
from pathlib import Path

import pytest

from export_support import (FILE_ALIGNMENT, HIGH_BIT, PE_OFFSET, SECTION_ALIGNMENT, aligned, ico_file, pe_file, pe_sections,
                            read_resources, read_version_info)

import pe_imports
import pe_resources
from package_desktop import PackageError

ICON_TYPE, RCDATA, GROUP_TYPE, VERSION_TYPE, MANIFEST_TYPE = 3, 10, 14, 16, 24
# Outside ASCII, one letter outside the basic plane too
NAME = "Моя игра \U0001d518"
ICON = ico_file((16, b"a small image"), (0, b"a large image" * 40))
RESOURCES = {
    VERSION_TYPE: {1: {1033: b"old version"}},
    MANIFEST_TYPE: {1: {1033: b"<assembly/>"}},
    RCDATA: {7: {1033: b"numbered"}, "SETTINGS": {0: b"named"}},
    GROUP_TYPE: {101: {1033: b"old group"}},
    ICON_TYPE: {9: {1033: b"old icon"}},
}
IMPORTS = ["KERNEL32.dll", "vulkan-1.dll"]
OPTIONAL = PE_OFFSET + 4 + 20
CERTIFICATE_DIRECTORY = OPTIONAL + 112 + 4 * 8


def executable(tmp_path: Path, data: bytes) -> Path:
    file = tmp_path / "Game.exe"
    file.write_bytes(data)
    return file


def branded(tmp_path: Path, *, icon: bytes | None = ICON) -> Path:
    file = executable(tmp_path, pe_file(IMPORTS, resources=RESOURCES))
    pe_resources.brand(file, name=NAME, version="12.3.4", icon=icon)
    return file


def patched(data: bytes, offset: int, layout: str, *values) -> bytes:
    out = bytearray(data)
    struct.pack_into(layout, out, offset, *values)
    return bytes(out)


def test_the_version_resource_carries_the_name_and_the_version(tmp_path):
    resources = read_resources(branded(tmp_path).read_bytes())

    fixed, strings, translation = read_version_info(resources[VERSION_TYPE][1][1033])

    assert strings == {"FileDescription": NAME, "FileVersion": "12.3.4", "InternalName": NAME, "OriginalFilename": f"{NAME}.exe",
                       "ProductName": NAME, "ProductVersion": "12.3.4"}
    number = (12 << 16 | 3, 4 << 16)
    assert fixed == (0xFEEF04BD, 0x00010000, *number, *number, 0x3F, 0, 0x40004, 1, 0, 0, 0)
    assert translation == (0x409, 1200)


def test_the_icons_are_the_images_of_the_ico(tmp_path):
    resources = read_resources(branded(tmp_path).read_bytes())

    assert resources[ICON_TYPE] == {1: {1033: b"a small image"}, 2: {1033: b"a large image" * 40}}
    group = struct.pack("<HHH", 0, 1, 2) + struct.pack("<BBBBHHIH", 16, 16, 0, 0, 1, 32, 13, 1)
    group += struct.pack("<BBBBHHIH", 0, 0, 0, 0, 1, 32, 520, 2)
    assert resources[GROUP_TYPE] == {1: {1033: group}}


def test_without_an_icon_the_icons_of_the_build_stay(tmp_path):
    resources = read_resources(branded(tmp_path, icon=None).read_bytes())

    assert resources[ICON_TYPE] == RESOURCES[ICON_TYPE]
    assert resources[GROUP_TYPE] == RESOURCES[GROUP_TYPE]


def test_the_other_resources_the_sections_and_the_imports_stay(tmp_path):
    before = pe_file(IMPORTS, resources=RESOURCES)

    file = branded(tmp_path)
    after = file.read_bytes()

    resources = read_resources(after)
    assert resources[MANIFEST_TYPE] == RESOURCES[MANIFEST_TYPE]
    assert resources[RCDATA] == RESOURCES[RCDATA]
    assert pe_imports.imported_libraries(file) == IMPORTS
    for (_, _, address, raw_size, raw_offset), kept in zip(pe_sections(before), pe_sections(after)):
        assert (address, raw_size, raw_offset) == kept[2:]
        assert after[raw_offset:raw_offset + raw_size] == before[raw_offset:raw_offset + raw_size]


def test_the_tree_is_a_section_of_its_own_behind_the_last(tmp_path):
    data = branded(tmp_path).read_bytes()

    sections = pe_sections(data)

    assert [section[0] for section in sections] == [".rdata", ".oldrsrc", ".reloc", ".rsrc"]
    (_, size, address, _, _), (_, new_size, new_address, raw_size, raw_offset) = sections[-2:]
    assert new_address == address + aligned(size, SECTION_ALIGNMENT)
    assert raw_offset % FILE_ALIGNMENT == 0 and raw_size == aligned(new_size, FILE_ALIGNMENT)
    assert len(data) == raw_offset + raw_size
    size_of_image, _, checksum = struct.unpack_from("<III", data, OPTIONAL + 56)
    assert size_of_image == new_address + aligned(new_size, SECTION_ALIGNMENT)
    assert checksum == 0
    assert struct.unpack_from("<II", data, OPTIONAL + 112 + 2 * 8) == (new_address, new_size)


def test_the_entries_are_in_the_order_the_loader_searches(tmp_path):
    resources = read_resources(branded(tmp_path).read_bytes())

    assert list(resources) == sorted(resources)
    assert list(resources[RCDATA]) == ["SETTINGS", 7], "names come before ids"


def looping(data: bytes) -> bytes:
    """The first entry of the root points back at the root."""
    tree = pe_sections(data)[1][4]
    return patched(data, tree + 16 + 4, "<I", HIGH_BIT)


RESOURCED = pe_file(IMPORTS, resources=RESOURCES)
HEADERS_END = OPTIONAL + 240 + 3 * 40


@pytest.mark.parametrize("data, icon, reason", [
    (b"MZ" + bytes(200), None, "no PE signature"),
    (pe_file(IMPORTS, bits=32, resources=RESOURCES), None, "not a 64-bit"),
    (pe_file(IMPORTS), None, "no resource directory"),
    (patched(RESOURCED, CERTIFICATE_DIRECTORY, "<II", 0x2000, 8), None, "signed"),
    (patched(RESOURCED, OPTIONAL + 60, "<I", HEADERS_END), None, "no room"),
    (patched(RESOURCED, HEADERS_END + 8, "<B", 1), None, "no room"),
    (RESOURCED + b"an installer's payload", None, "does not end"),
    (RESOURCED[:-1], None, "does not end"),
    (looping(RESOURCED), None, "loops"),
    (pe_file(resources={ICON_TYPE: {1: {1033: {1: b"too deep"}}}}), None, "deeper"),
    (RESOURCED, b"\x89PNG\r\n\x1a\n" + bytes(40), "no .ico"),
    (RESOURCED, ICON[:-1], "outside"),
    (RESOURCED, ico_file(), "no .ico"),
], ids=["not PE", "32-bit", "no resources", "signed", "no header slot", "header slot in use", "overlay", "cut short", "loop",
        "too deep", "a PNG for an icon", "an image outside the icon", "an icon of no images"])
def test_a_file_that_cannot_be_rewritten_is_refused_and_left_as_it_was(tmp_path, data, icon, reason):
    file = executable(tmp_path, data)

    with pytest.raises(PackageError, match=reason) as refused:
        pe_resources.brand(file, name=NAME, version="1.0.0", icon=icon)

    assert "Game.exe" in str(refused.value)
    assert file.read_bytes() == data
