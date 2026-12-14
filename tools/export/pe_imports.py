"""The names of the libraries a Windows executable or DLL loads, read from the file itself, so a package is checked with no tool of a
compiler and on any host. Standard library only."""

from __future__ import annotations

import struct
from collections.abc import Iterator
from pathlib import Path

from package_desktop import PackageError

DOS_MAGIC = b"MZ"
PE_OFFSET_AT = 0x3C  # in the DOS header
PE_SIGNATURE = b"PE\0\0"
COFF_HEADER = struct.Struct("<HHIIIHH")
# By the magic of the optional header (PE32, PE32+): where in it the count of data directories is, which follow the count
DIRECTORY_COUNT_AT = {0x10B: 92, 0x20B: 108}
DIRECTORY = struct.Struct("<II")  # RVA, size
SECTION_HEADER = struct.Struct("<8sIIIIIIHHI")
IMPORT_DIRECTORY = 1
DELAY_IMPORT_DIRECTORY = 13
IMPORT_DESCRIPTOR = struct.Struct("<IIIII")  # the fourth field is the RVA of the name
DELAY_DESCRIPTOR = struct.Struct("<IIIIIIII")  # the attributes, then the RVA of the name
DELAY_BY_RVA = 1  # the attribute of a descriptor whose fields are RVAs and not addresses: the only form of a 64-bit file


def _imports(data: bytes) -> list[str]:
    if not data.startswith(DOS_MAGIC):
        raise ValueError("no MZ header")
    (signature,) = struct.unpack_from("<I", data, PE_OFFSET_AT)
    if data[signature:signature + len(PE_SIGNATURE)] != PE_SIGNATURE:
        raise ValueError("no PE signature")
    coff = signature + len(PE_SIGNATURE)
    _, section_count, _, _, _, optional_size, _ = COFF_HEADER.unpack_from(data, coff)
    optional = coff + COFF_HEADER.size
    (magic,) = struct.unpack_from("<H", data, optional)
    if magic not in DIRECTORY_COUNT_AT:
        raise ValueError(f"an optional header of the unknown kind {magic:#x}")
    count_at = optional + DIRECTORY_COUNT_AT[magic]
    (directory_count,) = struct.unpack_from("<I", data, count_at)
    sections = [SECTION_HEADER.unpack_from(data, optional + optional_size + index * SECTION_HEADER.size) for index in range(section_count)]

    def offset_of(rva: int) -> int:
        for _, _, address, raw_size, raw_offset, *_ in sections:
            if address <= rva < address + raw_size:
                return raw_offset + rva - address
        raise ValueError(f"the address {rva:#x} is in no section of the file")

    def name_at(rva: int) -> str:
        start = offset_of(rva)
        end = data.find(b"\0", start)
        if end <= start:
            raise ValueError("an import without a name")
        return data[start:end].decode("ascii")

    def descriptors(directory: int, layout: struct.Struct) -> Iterator[tuple]:
        if directory >= directory_count:
            return
        rva, _ = DIRECTORY.unpack_from(data, count_at + 4 + directory * DIRECTORY.size)
        if rva == 0:
            return
        offset = offset_of(rva)
        # A descriptor of zeros ends the table; a table that runs out of the file fails to unpack
        while any(fields := layout.unpack_from(data, offset)):
            yield fields
            offset += layout.size

    names = [name_at(fields[3]) for fields in descriptors(IMPORT_DIRECTORY, IMPORT_DESCRIPTOR)]
    for attributes, name, *_ in descriptors(DELAY_IMPORT_DIRECTORY, DELAY_DESCRIPTOR):
        if not attributes & DELAY_BY_RVA:
            raise ValueError("delay imports by address")
        names.append(name_at(name))
    return names


def imported_libraries(file: Path) -> list[str]:
    """The DLL names that `file` (PE32 or PE32+) imports, the delay loads included. A file that cannot be read as PE is a
    PackageError, never an empty list."""
    try:
        return _imports(file.read_bytes())
    except (OSError, struct.error, ValueError) as error:
        raise PackageError(f"cannot read the imports of {file}: {error}") from error
