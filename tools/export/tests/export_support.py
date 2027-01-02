"""Shared by the tests of tools/export: a game that looks built, made of text files in a temp folder."""

import json
import struct
import subprocess
import sys
from pathlib import Path

# tools/export, where the modules under test are (the tests run from a start folder of their own)
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
# fake_executable.py
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "control" / "tests"))

TARGET = "Game"

# Where the synthetic PE has its headers and its first section
PE_OFFSET = 0x40
SECTION_RVA = 0x1000
SECTION_OFFSET = 0x400
SECTION_ALIGNMENT = 0x1000
FILE_ALIGNMENT = 0x200
HIGH_BIT = 0x80000000


def write(path: Path, text: str = "") -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes((text or path.name).encode("utf-8"))  # the same bytes on every OS: some cases pin a hash of them
    return path


class FakeGame:
    """A project whose game root and engine root hold content, and a build folder with the manifest of `target` (with `version` when
    given)."""

    def __init__(self, root: Path, preset: str = "preset", version: str | None = None, target: str = TARGET):
        self.project = root / "project"
        self.engine_root = self.project / "engine"
        self.app_root = self.project / "game"
        self.build = self.project / "build" / "export" / preset
        self.executable = write(self.build / "bin" / target)
        self.executable.chmod(0o755)
        self.notices = write(self.build / "bin" / "THIRD_PARTY_NOTICES.txt")
        self.library = write(self.build / "lib" / "libfake.2.0.dylib")
        for content in (self.engine_root, self.app_root):
            write(content / "config" / "App.xml", f"<{content.name}/>")
            write(content / "assets" / "art" / f"{content.name}.png")
        # A manifest of a build from before the key has no version
        versioned = {"version": version} if version else {}
        self.manifest = write(self.build / "export" / f"{target}.json", json.dumps({
            "target": target,
            **versioned,
            "executable": str(self.executable),
            "engineRoot": str(self.engine_root),
            "appRoot": str(self.app_root),
            "notices": str(self.notices),
            "libraries": [{"source": str(self.library), "name": "libfake.2.dylib"}],
        }))


def commit(repo: Path, times: int = 1) -> None:
    """Adds empty commits to the git repository at `repo`, which is made first when the folder is none."""
    git = ["git", "-C", str(repo), "-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false"]
    if not (repo / ".git").exists():
        subprocess.run([*git, "init", "-q"], check=True)
    for _ in range(times):
        subprocess.run([*git, "commit", "-q", "--allow-empty", "-m", "c"], check=True)


def keep_changelog(app_root: Path, version: str = "4.5.6\n") -> None:
    """Turns the app's changelog on."""
    write(app_root / "changelog" / "version.txt", version)
    write(app_root / "changelog" / "entry.md")
    write(app_root / "CHANGELOG.md")


def tree(folder: Path) -> dict[str, bytes | None]:
    """Every file (its bytes) and folder (None) below `folder`: equal trees mean nothing was written or removed."""
    return {path.relative_to(folder).as_posix(): path.read_bytes() if path.is_file() else None for path in sorted(folder.rglob("*"))}


def aligned(value: int, boundary: int) -> int:
    return (value + boundary - 1) // boundary * boundary


def _resource_section(types: dict, rva: int) -> bytes:
    """A resource directory at `rva` of {type: {name: {language: bytes}}}, a str key being a named entry. Depth first and in the order
    given per kind, which is not the layout of the code under test."""
    out = bytearray()

    def directory(node: dict) -> int:
        at = len(out)
        keys = sorted(node, key=lambda key: isinstance(key, int))
        named = sum(isinstance(key, str) for key in keys)
        out.extend(struct.pack("<IIHHHH", 0, 0, 4, 0, named, len(keys) - named))
        entries = len(out)
        out.extend(bytes(8 * len(keys)))
        for index, key in enumerate(keys):
            identifier = key
            if isinstance(key, str):
                identifier = len(out) | HIGH_BIT
                out.extend(struct.pack("<H", len(key)) + key.encode("utf-16-le"))
            child = node[key]
            if isinstance(child, dict):
                target = directory(child) | HIGH_BIT
            else:
                target = len(out)
                out.extend(struct.pack("<IIII", rva + target + 16, len(child), 1252, 0) + child)
            struct.pack_into("<II", out, entries + 8 * index, identifier, target)
        return at

    directory(types)
    return bytes(out)


def pe_file(imports=(), delayed=(), *, bits: int = 64, delay_attributes: int = 1, resources: dict | None = None) -> bytes:
    """A PE whose `.rdata` holds the two import tables and the names, with what the tools look at and nothing else. With `resources`
    ({type: {name: {language: bytes}}}) a `.rsrc` and a `.reloc` follow it, as a linker lays them out."""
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
    sections = [(b".rdata", section)]
    if resources is not None:
        address = SECTION_RVA + aligned(len(section), SECTION_ALIGNMENT)
        tree = _resource_section(resources, address)
        directories[2] = (address, len(tree))
        sections += [(b".rsrc", tree), (b".reloc", b"relocations!")]

    headers = b""
    body = b""
    address = SECTION_RVA
    for name, data in sections:
        # The plain form ends where its names do, so that cutting a byte off the file cuts a name
        raw_size = len(data) if resources is None else aligned(len(data), FILE_ALIGNMENT)
        headers += struct.pack("<8sIIIIIIHHI", name, len(data), address, raw_size, SECTION_OFFSET + len(body), 0, 0, 0, 0, 0)
        body += data.ljust(raw_size, b"\0")
        address += aligned(len(data), SECTION_ALIGNMENT)

    optional = bytearray(struct.pack("<H", magic).ljust(count_at, b"\0") + struct.pack("<I", 16))
    struct.pack_into("<II", optional, 32, SECTION_ALIGNMENT, FILE_ALIGNMENT)
    # The size of the image, the size of the headers, a checksum
    struct.pack_into("<III", optional, 56, address, SECTION_OFFSET, 0x1234)
    optional += b"".join(struct.pack("<II", *directory) for directory in directories)
    header = b"MZ".ljust(0x3C, b"\0") + struct.pack("<I", PE_OFFSET)
    header += b"PE\0\0" + struct.pack("<HHIIIHH", 0x8664, len(sections), 0, 0, 0, optional_size, 0) + bytes(optional) + headers
    return header.ljust(SECTION_OFFSET, b"\0") + body


def pe_sections(data: bytes) -> list[tuple[str, int, int, int, int]]:
    """(name, virtual size, address, raw size, raw offset) per section."""
    (signature,) = struct.unpack_from("<I", data, 0x3C)
    (count,) = struct.unpack_from("<H", data, signature + 6)
    (optional_size,) = struct.unpack_from("<H", data, signature + 20)
    sections = []
    for index in range(count):
        name, *fields = struct.unpack_from("<8sIIII", data, signature + 24 + optional_size + 40 * index)
        sections.append((name.rstrip(b"\0").decode("ascii"), *fields))
    return sections


def read_resources(data: bytes) -> dict:
    """The resources of a 64-bit PE as {type: {name: {language: bytes}}}, each directory in the order of the file."""
    (signature,) = struct.unpack_from("<I", data, 0x3C)
    (resource_rva,) = struct.unpack_from("<I", data, signature + 24 + 112 + 2 * 8)

    def offset_of(rva: int) -> int:
        for _, _, address, raw_size, raw_offset in pe_sections(data):
            if address <= rva < address + raw_size:
                return raw_offset + rva - address
        raise AssertionError(f"{rva:#x} is in no section")

    base = offset_of(resource_rva)

    def directory(at: int) -> dict:
        *_, named, numbered = struct.unpack_from("<IIHHHH", data, base + at)
        found = {}
        for index in range(named + numbered):
            key, target = struct.unpack_from("<II", data, base + at + 16 + 8 * index)
            if key & HIGH_BIT:
                start = base + (key ^ HIGH_BIT)
                (length,) = struct.unpack_from("<H", data, start)
                key = data[start + 2:start + 2 + 2 * length].decode("utf-16-le")
            if target & HIGH_BIT:
                found[key] = directory(target ^ HIGH_BIT)
            else:
                rva, size, _, _ = struct.unpack_from("<IIII", data, base + target)
                found[key] = data[offset_of(rva):offset_of(rva) + size]
        return found

    return directory(0)


def read_version_info(blob: bytes) -> tuple[tuple[int, ...], dict[str, str], tuple[int, int]]:
    """(the fields of VS_FIXEDFILEINFO, the strings, the translation) of a VERSIONINFO."""
    def block(at: int) -> tuple[str, bytes, dict]:
        length, value_length, text = struct.unpack_from("<HHH", blob, at)
        end = at + 6
        while blob[end:end + 2] != b"\0\0":
            end += 2
        value_at = aligned(end + 2, 4)
        value_size = value_length * 2 if text else value_length
        children = {}
        child = aligned(value_at + value_size, 4)
        while child < at + length:
            parsed = block(child)
            children[parsed[0]] = parsed
            child = aligned(child + struct.unpack_from("<H", blob, child)[0], 4)
        return blob[at + 6:end].decode("utf-16-le"), blob[value_at:value_at + value_size], children

    key, value, children = block(0)
    assert key == "VS_VERSION_INFO" and struct.unpack_from("<H", blob)[0] == len(blob)
    table = children["StringFileInfo"][2]["040904B0"][2]
    strings = {name: child[1].decode("utf-16-le").removesuffix("\0") for name, child in table.items()}
    translation = struct.unpack("<HH", children["VarFileInfo"][2]["Translation"][1])
    return struct.unpack("<13I", value), strings, translation


def ico_file(*images: tuple[int, bytes]) -> bytes:
    """An .ico of (side in pixels, 0 for 256; image)."""
    offset = 6 + 16 * len(images)
    entries, body = b"", b""
    for side, image in images:
        entries += struct.pack("<BBBBHHII", side, side, 0, 0, 1, 32, len(image), offset + len(body))
        body += image
    return struct.pack("<HHH", 0, 1, len(images)) + entries + body
