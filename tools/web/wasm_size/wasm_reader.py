"""Reads the structure of a `.wasm` file: its sections, the byte range of every function body, the data segments and the function
names of the `name` section. Nothing is decoded or validated beyond what the sizes need. Standard library only, Python 3.10+.

The rules of the binary format this relies on (https://webassembly.github.io/spec/core/binary/modules.html):

- The file is the 8 bytes `\\0asm` + version 1 (little endian), then sections to the end of the file, nothing after them.
- A section is an id byte, its payload size as an unsigned LEB128 (u32) and the payload. Id 0 is a custom section: the payload starts
  with its name (a LEB128 length and UTF-8 bytes). The standard ids are 1 type, 2 import, 3 function, 4 table, 5 memory, 6 global,
  7 export, 8 start, 9 elem, 10 code, 11 data, 12 datacount, 13 tag; an id this reader does not know is kept as a section.
- The function index space is the imported functions (kind 0 of the import section) followed by the code section's bodies, so the
  body at position `p` is function `function_imports + p`. Other kinds of import (table, memory, global, tag) take no function index.
- The code section is a count and, per function, a LEB128 body size and the body: `FunctionBody.size` includes that size LEB.
- A data segment is a flag (0 active in memory 0, 1 passive, 2 active in the memory that follows), for an active one an init
  expression ending in `0x0b`, a LEB128 length and the bytes. The expression is parsed, not scanned for `0x0b`: `i32.const 11` is
  the bytes `41 0b` and the end byte follows it.
- The `name` custom section is subsections of an id byte, a LEB128 size and a payload; subsection 1 is the function names, a vector
  of (function index, name). A Release build strips the section (`tools/web/wasm_size/CLAUDE.md`), so `function_names` is then `{}`.

The file is read as one `bytes` and offsets are kept, so a section costs no copy. Every malformed input raises `WasmError` naming the
offset: a short file, a bad magic or version, a LEB128 or a size running past its section, sections that do not add up to the file.
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import NamedTuple

MAGIC = b"\x00asm"
SUPPORTED_VERSION = 1
HEADER_SIZE = 8

CUSTOM_SECTION_ID = 0
IMPORT_SECTION_ID = 2
CODE_SECTION_ID = 10
DATA_SECTION_ID = 11
SECTION_NAMES = {
    1: "type",
    2: "import",
    3: "function",
    4: "table",
    5: "memory",
    6: "global",
    7: "export",
    8: "start",
    9: "elem",
    10: "code",
    11: "data",
    12: "datacount",
    13: "tag",
}
ONCE_SECTION_IDS = (IMPORT_SECTION_ID, CODE_SECTION_ID, DATA_SECTION_ID)
NAME_SECTION = "name"
# How the name of a function starts while it is mangled, and when the file gives it none (`func[<index>]`)
MANGLED_PREFIX = "_Z"
UNNAMED_PREFIX = "func["
FUNCTION_NAMES_SUBSECTION = 1

IMPORT_FUNCTION = 0
IMPORT_TABLE = 1
IMPORT_MEMORY = 2
IMPORT_GLOBAL = 3
IMPORT_TAG = 4

LIMITS_HAS_MAX = 0x01
LIMITS_HAS_PAGE_SIZE = 0x08

DATA_ACTIVE = 0
DATA_PASSIVE = 1
DATA_ACTIVE_WITH_MEMORY = 2

U32_BYTES = 5
U64_BYTES = 10

# Opcodes of a constant expression: the operand each one carries ("sleb", "uleb", a number of raw bytes) or none
EXPR_END = 0x0B
EXPR_OPERANDS = {
    0x41: "sleb",  # i32.const
    0x42: "sleb",  # i64.const
    0x23: "uleb",  # global.get
    0x43: 4,  # f32.const
    0x44: 8,  # f64.const
    0xD0: 1,  # ref.null
    0xD2: "uleb",  # ref.func
    0x6A: 0,  # i32.add, i32.sub, i32.mul, i64.add, i64.sub, i64.mul (extended constants)
    0x6B: 0,
    0x6C: 0,
    0x7C: 0,
    0x7D: 0,
    0x7E: 0,
}


class WasmError(Exception):
    """The one error of tools/web/wasm_size: a file that is not a `.wasm` this reader can follow, or a map or a name it cannot use."""


class Section(NamedTuple):
    id: int
    custom_name: str | None
    offset: int
    header_size: int
    payload_size: int

    @property
    def name(self) -> str:
        """A custom section by its name, a standard one by the name of its id, any other by `section <id>`."""
        if self.custom_name is not None:
            return self.custom_name
        return SECTION_NAMES.get(self.id, f"section {self.id}")

    @property
    def payload_offset(self) -> int:
        return self.offset + self.header_size

    @property
    def size(self) -> int:
        return self.header_size + self.payload_size


class FunctionBody(NamedTuple):
    index: int
    offset: int
    size: int


@dataclass
class WasmModule:
    size: int
    version: int
    sections: list[Section]
    function_imports: int = 0
    bodies: list[FunctionBody] = field(default_factory=list)
    # Bytes of the code section's count, which a linker may pad beyond the shortest LEB128
    code_count_size: int = 0
    data_segments: int = 0
    data_bytes: int = 0
    function_names: dict[int, str] = field(default_factory=dict)


def read_uleb(data: bytes, pos: int, end: int, max_bytes: int = U32_BYTES) -> tuple[int, int]:
    """(value, position after it) of an unsigned LEB128 at `pos`, which must end before `end` and take at most `max_bytes`."""
    start = pos
    result = 0
    shift = 0
    for _ in range(max_bytes):
        if pos >= end:
            raise WasmError(f"offset {start}: a LEB128 runs past the end ({end})")
        byte = data[pos]
        pos += 1
        result |= (byte & 0x7F) << shift
        if not byte & 0x80:
            if max_bytes == U32_BYTES and result >> 32:
                raise WasmError(f"offset {start}: a LEB128 does not fit 32 bits")
            return result, pos
        shift += 7
    raise WasmError(f"offset {start}: a LEB128 longer than {max_bytes} bytes")


def skip_sleb(data: bytes, pos: int, end: int) -> int:
    start = pos
    for _ in range(U64_BYTES):
        if pos >= end:
            raise WasmError(f"offset {start}: a LEB128 runs past the end ({end})")
        byte = data[pos]
        pos += 1
        if not byte & 0x80:
            return pos
    raise WasmError(f"offset {start}: a LEB128 longer than {U64_BYTES} bytes")


def skip_bytes(pos: int, count: int, end: int) -> int:
    if count > end - pos:
        raise WasmError(f"offset {pos}: {count} bytes run past the end ({end})")
    return pos + count


def read_name(data: bytes, pos: int, end: int) -> tuple[str, int]:
    length, pos = read_uleb(data, pos, end)
    stop = skip_bytes(pos, length, end)
    return bytes(data[pos:stop]).decode("utf-8", errors="replace"), stop


def skip_limits(data: bytes, pos: int, end: int) -> int:
    flags, pos = read_uleb(data, pos, end)
    # The sizes are u64 under memory64 and table64, so up to ten bytes
    _, pos = read_uleb(data, pos, end, U64_BYTES)
    if flags & LIMITS_HAS_MAX:
        _, pos = read_uleb(data, pos, end, U64_BYTES)
    if flags & LIMITS_HAS_PAGE_SIZE:
        _, pos = read_uleb(data, pos, end)
    return pos


def count_function_imports(data: bytes, start: int, end: int) -> int:
    count, pos = read_uleb(data, start, end)
    functions = 0
    for _ in range(count):
        _, pos = read_name(data, pos, end)
        _, pos = read_name(data, pos, end)
        kind_offset = pos
        pos = skip_bytes(pos, 1, end)
        kind = data[kind_offset]
        if kind == IMPORT_FUNCTION:
            _, pos = read_uleb(data, pos, end)
            functions += 1
        elif kind == IMPORT_TABLE:
            pos = skip_limits(data, skip_bytes(pos, 1, end), end)
        elif kind == IMPORT_MEMORY:
            pos = skip_limits(data, pos, end)
        elif kind == IMPORT_GLOBAL:
            pos = skip_bytes(pos, 2, end)
        elif kind == IMPORT_TAG:
            pos = skip_bytes(pos, 1, end)
            _, pos = read_uleb(data, pos, end)
        else:
            raise WasmError(f"offset {kind_offset}: unknown import kind {kind}")
    if pos != end:
        raise WasmError(f"offset {pos}: the import section has {end - pos} bytes after its last import")
    return functions


def read_bodies(data: bytes, start: int, end: int, first_index: int) -> tuple[list[FunctionBody], int]:
    """(the bodies of a code section, the offset after its count)."""
    count, pos = read_uleb(data, start, end)
    count_end = pos
    bodies = []
    for position in range(count):
        body_offset = pos
        length, pos = read_uleb(data, pos, end)
        pos = skip_bytes(pos, length, end)
        bodies.append(FunctionBody(first_index + position, body_offset, pos - body_offset))
    if pos != end:
        raise WasmError(f"offset {pos}: the code section has {end - pos} bytes after its last body")
    return bodies, count_end


def skip_init_expression(data: bytes, pos: int, end: int) -> int:
    while True:
        opcode_offset = pos
        pos = skip_bytes(pos, 1, end)
        opcode = data[opcode_offset]
        if opcode == EXPR_END:
            return pos
        operand = EXPR_OPERANDS.get(opcode)
        if operand is None:
            raise WasmError(f"offset {opcode_offset}: opcode 0x{opcode:02x} in a constant expression")
        if operand == "sleb":
            pos = skip_sleb(data, pos, end)
        elif operand == "uleb":
            _, pos = read_uleb(data, pos, end)
        else:
            pos = skip_bytes(pos, operand, end)


def read_data_segments(data: bytes, start: int, end: int) -> tuple[int, int]:
    """(segment count, total bytes of the segments' contents)."""
    count, pos = read_uleb(data, start, end)
    total = 0
    for _ in range(count):
        flag_offset = pos
        flag, pos = read_uleb(data, pos, end)
        if flag == DATA_ACTIVE:
            pos = skip_init_expression(data, pos, end)
        elif flag == DATA_ACTIVE_WITH_MEMORY:
            _, pos = read_uleb(data, pos, end)
            pos = skip_init_expression(data, pos, end)
        elif flag != DATA_PASSIVE:
            raise WasmError(f"offset {flag_offset}: unknown data segment flag {flag}")
        length, pos = read_uleb(data, pos, end)
        pos = skip_bytes(pos, length, end)
        total += length
    if pos != end:
        raise WasmError(f"offset {pos}: the data section has {end - pos} bytes after its last segment")
    return count, total


def read_function_names(data: bytes, start: int, end: int) -> dict[int, str]:
    """The names of subsection 1 of a `name` section whose payload (after the section's own name) is `start` to `end`."""
    names: dict[int, str] = {}
    pos = start
    while pos < end:
        subsection_id = data[pos]
        size, pos = read_uleb(data, pos + 1, end)
        stop = skip_bytes(pos, size, end)
        if subsection_id == FUNCTION_NAMES_SUBSECTION:
            count, cursor = read_uleb(data, pos, stop)
            for _ in range(count):
                index, cursor = read_uleb(data, cursor, stop)
                names[index], cursor = read_name(data, cursor, stop)
            if cursor != stop:
                raise WasmError(f"offset {cursor}: the function names have {stop - cursor} bytes after the last name")
        pos = stop
    return names


def read_section_header(data: bytes, pos: int, length: int) -> tuple[int, int, int]:
    """(id, header size, payload size) of the section at `pos`, checked to end inside the file."""
    section_id = data[pos]
    size, payload_start = read_uleb(data, pos + 1, length)
    if size > length - payload_start:
        raise WasmError(f"offset {pos}: a section of {size} bytes runs past the end of the file ({length})")
    return section_id, payload_start - pos, size


def read_module(data: bytes) -> WasmModule:
    length = len(data)
    if length < HEADER_SIZE:
        raise WasmError(f"offset 0: {length} bytes are too short for a .wasm header")
    if data[:4] != MAGIC:
        raise WasmError("offset 0: not a .wasm file (bad magic)")
    version = int.from_bytes(data[4:HEADER_SIZE], "little")
    if version != SUPPORTED_VERSION:
        raise WasmError(f"offset 4: unsupported .wasm version {version}")

    module = WasmModule(size=length, version=version, sections=[])
    seen: set[int | str] = set()
    code_start = code_end = -1
    name_range: tuple[int, int] | None = None
    pos = HEADER_SIZE
    while pos < length:
        section_id, header_size, payload_size = read_section_header(data, pos, length)
        payload_start = pos + header_size
        payload_end = payload_start + payload_size
        custom_name = None
        if section_id == CUSTOM_SECTION_ID:
            custom_name, content_start = read_name(data, payload_start, payload_end)
        module.sections.append(Section(section_id, custom_name, pos, header_size, payload_size))

        # The import, code, data and name sections may appear once; other custom sections may repeat
        once = NAME_SECTION if custom_name == NAME_SECTION else section_id if section_id in ONCE_SECTION_IDS else None
        if once is not None:
            if once in seen:
                raise WasmError(f"offset {pos}: the {module.sections[-1].name} section twice")
            seen.add(once)
        if section_id == IMPORT_SECTION_ID:
            module.function_imports = count_function_imports(data, payload_start, payload_end)
        elif section_id == CODE_SECTION_ID:
            code_start, code_end = payload_start, payload_end
        elif section_id == DATA_SECTION_ID:
            module.data_segments, module.data_bytes = read_data_segments(data, payload_start, payload_end)
        elif custom_name == NAME_SECTION:
            name_range = (content_start, payload_end)
        pos = payload_end

    # The imports come before the code in a valid file, but the index of a body must not depend on the order sections are met in
    if code_start >= 0:
        module.bodies, count_end = read_bodies(data, code_start, code_end, module.function_imports)
        module.code_count_size = count_end - code_start
    if name_range is not None:
        module.function_names = read_function_names(data, *name_range)
    return module
