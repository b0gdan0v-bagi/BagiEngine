"""The reader of a PE file's imports, on small files built here and on a DLL of the SDL_image submodule."""

import struct
from pathlib import Path

import pytest

import export_support  # noqa: F401  (puts tools/export on the path)

import pe_imports
from package_desktop import PackageError

WEBP = Path(__file__).resolve().parents[3] / "external" / "SDL_image" / "VisualC" / "external" / "optional" / "x64" / "libwebp-7.dll"

SECTION_RVA = 0x1000
SECTION_OFFSET = 0x400
PE_OFFSET = 0x40


def pe_file(imports=(), delayed=(), *, bits: int = 64, delay_attributes: int = 1) -> bytes:
    """A PE of one section that holds the two import tables and the names, with what the reader looks at and nothing else."""
    magic, count_at = (0x20B, 108) if bits == 64 else (0x10B, 92)
    optional_size = count_at + 4 + 16 * 8

    import_table = (len(imports) + 1) * 20
    delay_table = (len(delayed) + 1) * 32
    names = b""
    rvas = []
    for name in (*imports, *delayed):
        rvas.append(SECTION_RVA + import_table + delay_table + len(names))
        names += name.encode("ascii") + b"\0"
    section = b"".join(struct.pack("<IIIII", 1, 0, 0, rva, 1) for rva in rvas[:len(imports)]) + bytes(20)
    section += b"".join(struct.pack("<8I", delay_attributes, rva, 0, 0, 0, 0, 0, 0) for rva in rvas[len(imports):]) + bytes(32)
    section += names

    directories = [(0, 0)] * 16
    if imports:
        directories[1] = (SECTION_RVA, import_table)
    if delayed:
        directories[13] = (SECTION_RVA + import_table, delay_table)
    optional = struct.pack("<H", magic).ljust(count_at, b"\0") + struct.pack("<I", 16)
    optional += b"".join(struct.pack("<II", *directory) for directory in directories)
    header = b"MZ".ljust(0x3C, b"\0") + struct.pack("<I", PE_OFFSET)
    header += b"PE\0\0" + struct.pack("<HHIIIHH", 0x8664, 1, 0, 0, 0, optional_size, 0) + optional
    header += struct.pack("<8sIIIIIIHHI", b".rdata", len(section), SECTION_RVA, len(section), SECTION_OFFSET, 0, 0, 0, 0, 0)
    return header.ljust(SECTION_OFFSET, b"\0") + section


def read(tmp_path: Path, data: bytes) -> list[str]:
    file = tmp_path / "program.exe"
    file.write_bytes(data)
    return pe_imports.imported_libraries(file)


@pytest.mark.parametrize("bits", [32, 64])
def test_the_names_of_both_tables_are_read(tmp_path, bits):
    data = pe_file(["KERNEL32.dll", "vulkan-1.dll"], ["dbghelp.dll"], bits=bits)

    assert read(tmp_path, data) == ["KERNEL32.dll", "vulkan-1.dll", "dbghelp.dll"]


def test_a_file_that_imports_nothing_says_so(tmp_path):
    assert read(tmp_path, pe_file()) == []


@pytest.mark.parametrize("data", [
    b"",
    b"\x7fELF" + bytes(200),
    b"MZ" + bytes(200),
    pe_file(["KERNEL32.dll"])[:PE_OFFSET + 30],
    pe_file(["KERNEL32.dll"])[:SECTION_OFFSET],
    pe_file(["KERNEL32.dll"])[:-1],
    pe_file(delayed=["dbghelp.dll"], delay_attributes=0),
], ids=["empty", "another format", "DOS only", "cut header", "no section", "cut name", "delay by address"])
def test_a_file_that_cannot_be_read_is_an_error_and_no_empty_list(tmp_path, data):
    with pytest.raises(PackageError, match="program.exe"):
        read(tmp_path, data)


@pytest.mark.skipif(not WEBP.is_file(), reason="the SDL_image submodule is not there")
def test_a_dll_a_linker_made_is_read():
    names = [name.lower() for name in pe_imports.imported_libraries(WEBP)]

    assert "kernel32.dll" in names
    assert all(name.endswith(".dll") for name in names)
