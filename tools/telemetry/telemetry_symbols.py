"""What the stacks of a build are read by, kept on the building machine (`tools/telemetry/CLAUDE.md`, "Symbols").

A desktop entry is named by the identifier its crash records carry after `image:`, so it is read from the binary itself and
written exactly as `DescribeCrashImage` writes it (`src/Modules/BECore/Telemetry/TelemetryCrashPlatform*.cpp`).
"""

import json
import os
import shutil
import struct
import tempfile
from collections.abc import Mapping
from dataclasses import dataclass
from pathlib import Path
from typing import BinaryIO

STORE_VARIABLE = "BAGI_TELEMETRY_SYMBOLS"
BUILD_FILE = "build.json"
# The commits a page's `image:` line names, in its order
WEB_COMMITS = ("engine", "game")
# A header that claims more is damaged: nothing of it is allocated
_MAX_TABLE_BYTES = 1 << 24
_MAX_FAT_SLICES = 32

_MACHO_MAGICS = {b"\xcf\xfa\xed\xfe": ("<", 32), b"\xce\xfa\xed\xfe": ("<", 28)}  # magic -> byte order, header size
_FAT_MAGIC = b"\xca\xfe\xba\xbe"
_FAT_MAGIC_64 = b"\xca\xfe\xba\xbf"
_LC_UUID = 0x1B
_LC_SEGMENT_64 = 0x19
_CPU_NAMES = {0x01000007: "x86_64", 0x0100000C: "arm64"}
_ELF_MAGIC = b"\x7fELF"
_PT_NOTE = 4
_NT_GNU_BUILD_ID = 3


class SymbolsError(Exception):
    pass


@dataclass(frozen=True)
class Image:
    platform: str  # macos, linux, windows
    identifier: str
    arch: str = ""  # of a slice of a universal binary
    text_address: int = 0  # Mach-O: the address __TEXT is linked at, which the load address of an image stands for


def store_folder(environ: Mapping[str, str] = os.environ) -> Path:
    named = environ.get(STORE_VARIABLE)
    return Path(named).expanduser() if named else Path.home() / ".bagi" / "telemetry" / "symbols"


def _read(file: BinaryIO, offset: int, size: int) -> bytes:
    if not 0 <= size <= _MAX_TABLE_BYTES or not 0 <= offset < 1 << 62:
        raise SymbolsError("a damaged header")
    file.seek(offset)
    data = file.read(size)
    if len(data) != size:
        raise SymbolsError("the file is cut short")
    return data


def _macho_slice(file: BinaryIO, start: int, arch: str) -> Image:
    magic = _read(file, start, 4)
    if magic not in _MACHO_MAGICS:
        raise SymbolsError("not a Mach-O slice")
    order, header_size = _MACHO_MAGICS[magic]
    command_count, commands_size = struct.unpack(f"{order}II", _read(file, start + 16, 8))
    commands = _read(file, start + header_size, commands_size)
    position, identifier, text_address = 0, "", 0
    for _ in range(command_count):
        if position + 8 > len(commands):
            break
        command, size = struct.unpack_from(f"{order}II", commands, position)
        if size < 8:
            break
        if command == _LC_UUID and position + 24 <= len(commands):
            identifier = commands[position + 8:position + 24].hex()
        elif (command == _LC_SEGMENT_64 and position + 32 <= len(commands)
              and commands[position + 8:position + 24].rstrip(b"\0") == b"__TEXT"):
            text_address = struct.unpack_from(f"{order}Q", commands, position + 24)[0]
        position += size
    if not identifier:
        raise SymbolsError("the binary has no LC_UUID")
    return Image("macos", identifier, arch, text_address)


def _universal(file: BinaryIO, magic: bytes) -> list[Image]:
    count = struct.unpack(">I", _read(file, 4, 4))[0]
    if not 0 < count <= _MAX_FAT_SLICES:
        raise SymbolsError("not a universal binary")
    entry = ">IIQQII" if magic == _FAT_MAGIC_64 else ">IIIII"
    images = []
    for index in range(count):
        fields = struct.unpack(entry, _read(file, 8 + index * struct.calcsize(entry), struct.calcsize(entry)))
        images.append(_macho_slice(file, fields[2], _CPU_NAMES.get(fields[0], "")))
    return images


def _elf(file: BinaryIO) -> Image:
    ident = _read(file, 0, 16)
    wide, order = ident[4] == 2, ">" if ident[5] == 2 else "<"
    if wide:
        table = struct.unpack(f"{order}Q", _read(file, 0x20, 8))[0]
        entry_size, count = struct.unpack(f"{order}HH", _read(file, 0x36, 4))
    else:
        table = struct.unpack(f"{order}I", _read(file, 0x1C, 4))[0]
        entry_size, count = struct.unpack(f"{order}HH", _read(file, 0x2A, 4))
    if entry_size < (56 if wide else 32):
        raise SymbolsError("a damaged header")
    for index in range(count):
        header = _read(file, table + index * entry_size, entry_size)
        if struct.unpack_from(f"{order}I", header)[0] != _PT_NOTE:
            continue
        if wide:
            offset, size = struct.unpack_from(f"{order}Q", header, 8)[0], struct.unpack_from(f"{order}Q", header, 32)[0]
        else:
            offset, size = struct.unpack_from(f"{order}I", header, 4)[0], struct.unpack_from(f"{order}I", header, 16)[0]
        identifier = _build_id(_read(file, offset, size), order)
        if identifier:
            return Image("linux", identifier)
    raise SymbolsError("the binary was linked without a GNU build id")


def _build_id(notes: bytes, order: str) -> str:
    position = 0
    while position + 12 <= len(notes):
        name_size, value_size, kind = struct.unpack_from(f"{order}III", notes, position)
        value = position + 12 + (name_size + 3 & ~3)
        if kind == _NT_GNU_BUILD_ID and notes[position + 12:position + 12 + name_size] == b"GNU\0":
            return notes[value:value + value_size].hex()
        position = value + (value_size + 3 & ~3)
    return ""


def _portable_executable(file: BinaryIO) -> Image:
    headers = struct.unpack("<I", _read(file, 0x3C, 4))[0]
    # The signature, the COFF header and the optional header up to SizeOfImage
    data = _read(file, headers, 24 + 60)
    if data[:4] != b"PE\0\0":
        raise SymbolsError("not a PE executable")
    stamp = struct.unpack_from("<I", data, 8)[0]
    size = struct.unpack_from("<I", data, 24 + 56)[0]
    return Image("windows", f"{stamp:08X}{size:x}")


def read_images(binary: Path) -> list[Image]:
    """The identifiers of an executable: one, or one per slice of a universal Mach-O. SymbolsError for anything else."""
    with binary.open("rb") as file:
        magic = _read(file, 0, 4)
        if magic in _MACHO_MAGICS:
            return [_macho_slice(file, 0, "")]
        if magic in (_FAT_MAGIC, _FAT_MAGIC_64):
            return _universal(file, magic)
        if magic == _ELF_MAGIC:
            return [_elf(file)]
        if magic[:2] == b"MZ":
            return [_portable_executable(file)]
    raise SymbolsError(f"{binary} is not a Mach-O, ELF or PE executable")


def _new_entry(store: Path) -> Path:
    store.mkdir(parents=True, exist_ok=True)
    return Path(tempfile.mkdtemp(prefix=".new-", dir=store))


def _publish(staged: Path, entry: Path, build: dict) -> None:
    """An entry appears whole or not at all; one that another process published meanwhile stays."""
    (staged / BUILD_FILE).write_text(json.dumps(build, indent=2) + "\n", encoding="utf-8")
    try:
        staged.rename(entry)
    except OSError:
        if not (entry / BUILD_FILE).is_file():
            raise


def keep_binary(binary: Path, target: str, store: Path) -> list[Path]:
    """Copies a desktop executable, with its `.dSYM` or `.pdb` when one lies beside it, under each of its identifiers.
    An entry that exists is left as it is. Returns the entries."""
    entries = []
    for image in read_images(binary):
        entry = store / image.identifier
        entries.append(entry)
        if (entry / BUILD_FILE).is_file():
            continue
        staged = _new_entry(store)
        try:
            shutil.copy2(binary, staged / binary.name)
            debug_symbols = binary.with_name(f"{binary.name}.dSYM")
            if debug_symbols.is_dir():
                shutil.copytree(debug_symbols, staged / debug_symbols.name)
            program_database = binary.with_suffix(".pdb")
            if program_database != binary and program_database.is_file():
                shutil.copy2(program_database, staged / program_database.name)
            build = {"target": target, "platform": image.platform, "file": binary.name}
            if image.arch:
                build["arch"] = image.arch
            _publish(staged, entry, build)
        finally:
            shutil.rmtree(staged, ignore_errors=True)
    return entries


def web_entry_name(app: str, commits: Mapping[str, str]) -> str:
    return "-".join(["web", app, *(f"{name}-{commits[name]}" for name in WEB_COMMITS if name in commits)])


def keep_web(symbols_map: Path, app: str, commits: Mapping[str, str], store: Path) -> Path | None:
    """Keeps a page's symbol map under the commits its crash records name; None when `commits` names none of them.

    The map of the last package of these commits wins: that build is the one that gets served."""
    named = {name: commits[name] for name in WEB_COMMITS if name in commits}
    if not named:
        return None
    entry = store / web_entry_name(app, named)
    staged = _new_entry(store)
    try:
        shutil.copy2(symbols_map, staged / symbols_map.name)
        if entry.exists():
            shutil.rmtree(entry)
        _publish(staged, entry, {"target": app, "platform": "web", "file": symbols_map.name, "commits": named})
    finally:
        shutil.rmtree(staged, ignore_errors=True)
    return entry
