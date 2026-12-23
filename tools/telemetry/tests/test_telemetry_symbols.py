"""What is kept of a build: the identifiers read from binary headers, and the store."""

import contextlib
import io
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import telemetry  # noqa: E402
import telemetry_symbols  # noqa: E402
from telemetry_symbols import SymbolsError  # noqa: E402

UUID = bytes(range(0xA0, 0xB0))
BUILD_ID = bytes.fromhex("0123456789abcdef0123456789abcdef01234567")


def macho(uuid: bytes = UUID) -> bytes:
    other = struct.pack("<II", 0x2, 16) + bytes(8)
    commands = other + struct.pack("<II", 0x1B, 24) + uuid
    header = struct.pack("<IIIIIIII", 0xFEEDFACF, 0x0100000C, 0, 2, 2, len(commands), 0, 0)
    return header + commands


def universal(slices: list[tuple[int, bytes]]) -> bytes:
    offset, table, body = 4096, b"", b""
    for cpu, data in slices:
        table += struct.pack(">IIIII", cpu, 0, offset + len(body), len(data), 12)
        body += data.ljust(4096, b"\0")
    return (struct.pack(">II", 0xCAFEBABE, len(slices)) + table).ljust(offset, b"\0") + body


def elf(wide: bool = True, build_id: bytes = BUILD_ID) -> bytes:
    # A note of another owner first, so the reader has to step over its padded name and value
    notes = struct.pack("<III", 3, 2, 1) + b"XY\0\0" + b"ab\0\0"
    notes += struct.pack("<III", 4, len(build_id), 3) + b"GNU\0" + build_id
    header_size, entry_size = (64, 56) if wide else (52, 32)
    at = header_size + entry_size
    ident = b"\x7fELF" + bytes([2 if wide else 1, 1, 1]) + bytes(9)
    if wide:
        header = ident + struct.pack("<HHIQQQIHHHHHH", 2, 62, 1, 0, header_size, 0, 0, header_size, entry_size, 1, 0, 0, 0)
        program = struct.pack("<IIQQQQQQ", 4, 4, at, 0, 0, len(notes), len(notes), 4)
    else:
        header = ident + struct.pack("<HHIIIIIHHHHHH", 2, 3, 1, 0, header_size, 0, 0, header_size, entry_size, 1, 0, 0, 0)
        program = struct.pack("<IIIIIIII", 4, at, 0, 0, len(notes), len(notes), 4, 4)
    return header + program + notes


def portable_executable(stamp: int = 0x0012ABCD, size: int = 0x1F000) -> bytes:
    dos = b"MZ".ljust(0x3C, b"\0") + struct.pack("<I", 0x80)
    coff = b"PE\0\0" + struct.pack("<HHIIIHH", 0x8664, 0, stamp, 0, 0, 240, 0x22)
    optional = struct.pack("<H", 0x20B).ljust(56, b"\0") + struct.pack("<I", size)
    return dos.ljust(0x80, b"\0") + coff + optional.ljust(240, b"\0")


class SymbolsTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.store = self.root / "store"

    def binary(self, data: bytes, name: str = "App") -> Path:
        path = self.root / name
        path.write_bytes(data)
        return path

    def keep(self, path: Path, target: str = "App") -> list[Path]:
        return telemetry_symbols.keep_binary(path, target, self.store)

    def test_the_identifier_is_written_as_the_engine_writes_it(self):
        for data, platform, identifier in ((macho(), "macos", "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf"),
                                           (elf(), "linux", BUILD_ID.hex()),
                                           (elf(wide=False), "linux", BUILD_ID.hex()),
                                           # TimeDateStamp as eight upper case digits, SizeOfImage unpadded and lower case
                                           (portable_executable(), "windows", "0012ABCD1f000")):
            with self.subTest(platform=platform, size=len(data)):
                images = telemetry_symbols.read_images(self.binary(data))
                self.assertEqual([(image.platform, image.identifier) for image in images], [(platform, identifier)])

    def test_every_slice_of_a_universal_binary_has_an_entry(self):
        other = bytes(range(16))
        binary = self.binary(universal([(0x01000007, macho(other)), (0x0100000C, macho())]))
        entries = self.keep(binary)
        self.assertEqual([entry.name for entry in entries], [other.hex(), UUID.hex()])
        for entry, arch in zip(entries, ("x86_64", "arm64")):
            self.assertEqual(json.loads((entry / "build.json").read_text())["arch"], arch)
            self.assertEqual((entry / "App").read_bytes(), binary.read_bytes())

    def test_an_entry_holds_the_binary_and_the_debug_symbols_beside_it(self):
        binary = self.binary(macho())
        dwarf = self.root / "App.dSYM" / "Contents" / "Resources" / "DWARF" / "App"
        dwarf.parent.mkdir(parents=True)
        dwarf.write_bytes(b"dwarf")
        [entry] = self.keep(binary, "Target")
        self.assertEqual((entry / "App").read_bytes(), binary.read_bytes())
        self.assertEqual((entry / "App.dSYM" / "Contents" / "Resources" / "DWARF" / "App").read_bytes(), b"dwarf")
        self.assertEqual(json.loads((entry / "build.json").read_text()), {"target": "Target", "platform": "macos", "file": "App"})

        windows = self.binary(portable_executable(), "Game.exe")
        (self.root / "Game.pdb").write_bytes(b"pdb")
        [entry] = self.keep(windows)
        self.assertEqual((entry / "Game.pdb").read_bytes(), b"pdb")

    def test_an_entry_that_exists_is_left_as_it_is(self):
        [entry] = self.keep(self.binary(macho()))
        (entry / "App").write_bytes(b"first")
        self.keep(self.binary(macho()))
        self.assertEqual((entry / "App").read_bytes(), b"first")
        self.assertEqual([path.name for path in self.store.iterdir()], [entry.name])

    def test_a_damaged_binary_is_refused_and_leaves_nothing(self):
        cut = [data[:length] for data in (macho(), elf(), portable_executable()) for length in (0, 3, 20, 70)]
        fat = universal([(0x0100000C, macho())])
        cut += [fat[:6], fat[:40], b"#!/bin/sh\n", struct.pack(">II", 0xCAFEBABE, 0x34), macho()[:-1], elf()[:-1]]
        for data in cut:
            with self.subTest(data=data[:8], size=len(data)):
                with self.assertRaises(SymbolsError):
                    self.keep(self.binary(data))
        self.assertFalse(self.store.exists())

    def test_the_command_keeps_into_the_named_store_and_says_why_it_could_not(self):
        self.binary(macho())
        environ = {"BAGI_TELEMETRY_SYMBOLS": str(self.store)}
        output, errors = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
            kept = telemetry.main(["keep-symbols", "App", "--target", "App"], environ, self.root)
            self.binary(b"text", "notes")
            refused = telemetry.main(["keep-symbols", "notes", "--target", "App"], environ, self.root)
            missing = telemetry.main(["keep-symbols", "none", "--target", "App"], environ, self.root)
        self.assertEqual((kept, refused, missing), (0, 1, 1))
        self.assertTrue((self.store / UUID.hex() / "build.json").is_file())
        self.assertNotIn("Traceback", errors.getvalue())


if __name__ == "__main__":
    unittest.main()
