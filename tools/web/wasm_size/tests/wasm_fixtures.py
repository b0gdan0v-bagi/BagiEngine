"""Shared by the tests of tools/web/wasm_size: `.wasm` files written byte by byte in memory (no binary file is committed)."""

import sys
from pathlib import Path

# tools/web/wasm_size, where the modules are (the tests run from a start folder of their own)
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

HEADER = b"\x00asm\x01\x00\x00\x00"
EMPTY_BODY = b"\x00\x0b"

IMPORT_KINDS = {"func": 0, "table": 1, "memory": 2, "global": 3, "tag": 4}


def uleb(value: int) -> bytes:
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        if value:
            out.append(byte | 0x80)
        else:
            out.append(byte)
            return bytes(out)


def name_bytes(text: str) -> bytes:
    raw = text.encode("utf-8")
    return uleb(len(raw)) + raw


def section(section_id: int, payload: bytes) -> bytes:
    return bytes([section_id]) + uleb(len(payload)) + payload


def custom(name: str, payload: bytes = b"") -> bytes:
    return section(0, name_bytes(name) + payload)


def vector(items: list[bytes]) -> bytes:
    return uleb(len(items)) + b"".join(items)


def import_entry(kind: str, module: str = "env", field: str = "x") -> bytes:
    head = name_bytes(module) + name_bytes(field) + bytes([IMPORT_KINDS[kind]])
    descriptors = {
        "func": uleb(0),
        "table": b"\x70" + b"\x00" + uleb(1),
        "memory": b"\x03" + uleb(1) + uleb(65536),
        "global": b"\x7f\x00",
        "tag": b"\x00" + uleb(0),
    }
    return head + descriptors[kind]


def active_segment(payload: bytes, offset: int = 0) -> bytes:
    """An active segment of memory 0 at `offset`; the offset's LEB is one byte under 64, so 11 gives the bytes `41 0b 0b`."""
    sleb = bytes([offset & 0x7F]) if offset < 64 else bytes([(offset & 0x7F) | 0x80]) + uleb(offset >> 7)
    return uleb(0) + b"\x41" + sleb + b"\x0b" + uleb(len(payload)) + payload


def passive_segment(payload: bytes) -> bytes:
    return uleb(1) + uleb(len(payload)) + payload


def name_section(names: dict[int, str], other_subsections: tuple[tuple[int, bytes], ...] = ()) -> bytes:
    """A `name` section: subsections 0 and 2 (as `other_subsections`) around the function names of subsection 1."""
    entries = [uleb(index) + name_bytes(text) for index, text in names.items()]
    payload = bytes([1]) + uleb(len(vector(entries))) + vector(entries)
    others = b"".join(bytes([sub_id]) + uleb(len(body)) + body for sub_id, body in other_subsections)
    return custom("name", others + payload)


def module(
    imports: tuple[str, ...] = (),
    bodies: tuple[bytes, ...] = (),
    data: tuple[bytes, ...] | None = None,
    customs_before: tuple[bytes, ...] = (),
    customs_after: tuple[bytes, ...] = (),
    extra_sections: tuple[bytes, ...] = (),
) -> bytes:
    """A `.wasm` of a type section, `imports` (kinds of import), the function and code sections for `bodies` (the bytes of each
    body after its size), a data section of the given segments (none when `data` is None), custom sections before the type section
    and after the data section, and `extra_sections` (whole sections) right after the type section."""
    parts = [HEADER, *customs_before, section(1, vector([b"\x60\x00\x00"]))]
    parts += extra_sections
    if imports:
        parts.append(section(2, vector([import_entry(kind) for kind in imports])))
    if bodies:
        parts.append(section(3, vector([uleb(0)] * len(bodies))))
        parts.append(section(10, vector([uleb(len(body)) + body for body in bodies])))
    if data is not None:
        parts.append(section(11, vector(list(data))))
    parts += customs_after
    return b"".join(parts)
