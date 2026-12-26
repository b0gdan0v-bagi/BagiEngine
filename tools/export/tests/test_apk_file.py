"""apk_file.py: what a phone asks of an APK. The signature is checked by a reader of the v2 block written here and, with the SDK and a
JDK, by apksigner and zipalign."""

import hashlib
import json
import os
import struct
import subprocess
import types
import zipfile
from pathlib import Path

import pytest

from export_support import write

import android_signing  # first: it puts tools/mobile on the path
import android_apk
import apk_file
import rsa_key
from package_desktop import PackageError

# More than a chunk of the digest, and data deflate cannot shrink
LIBRARY = os.urandom(2 * 1024 * 1024 + 12345)
TEXT = b"a line that repeats\n" * 100_000
# Stored entries and a stand-in signature, which the editor's ExportApkFileTest holds its own writer to
CASES = json.loads((Path(__file__).parent / "android_apk_cases.json").read_text(encoding="utf-8"))


@pytest.fixture(scope="module")
def key(tmp_path_factory):
    return android_signing.signing_key(tmp_path_factory.mktemp("signer") / "key", log=lambda _line: None)


def entries(root: Path) -> list[apk_file.Entry]:
    library = root / "libgame.so"
    library.write_bytes(LIBRARY)
    return [apk_file.Entry("AndroidManifest.xml", b"<manifest/>"), apk_file.Entry("resources.arsc", b"table"),
            apk_file.Entry("res/mipmap-mdpi/ic_launcher.png", b"picture"), apk_file.Entry("assets/text.xml", TEXT),
            apk_file.Entry("assets/empty.txt", b""), apk_file.Entry("assets/ün/ïcode name.json", b"{}" * 100),
            apk_file.Entry("classes.dex", b"dex"), apk_file.Entry("lib/arm64-v8a/libgame.so", library)]


@pytest.fixture
def apk(tmp_path, key) -> Path:
    out = tmp_path / "game.apk"
    apk_file.write(out, entries(tmp_path), key.key, key.certificate)
    return out


def data_offset(data: bytes, entry: zipfile.ZipInfo) -> int:
    name, extra = struct.unpack_from("<HH", data, entry.header_offset + 26)
    return entry.header_offset + 30 + name + extra


@pytest.mark.parametrize("case", CASES, ids=[case["name"] for case in CASES])
def test_a_shared_case_gives_the_bytes_the_editor_writes(tmp_path, monkeypatch, case):
    certificate = rsa_key.Certificate(case["certificate"].encode(), case["publicKeyInfo"].encode(), 1, 1)
    monkeypatch.setattr(rsa_key, "read_private_key", lambda _path: types.SimpleNamespace(n=1, e=1))
    monkeypatch.setattr(rsa_key, "read_certificate", lambda _path: certificate)
    monkeypatch.setattr(rsa_key, "sign", lambda _key, _data: case["signature"].encode())
    out = tmp_path / "case.apk"

    apk_file.write(out, [apk_file.Entry(entry["name"], (entry["text"] * entry.get("repeat", 1)).encode()) for entry in case["entries"]],
                   tmp_path / "key", tmp_path / "certificate")

    assert hashlib.sha256(out.read_bytes()).hexdigest() == case["sha256"]


class Reader:
    """Values of the v2 block, each behind its length of 32 bits."""

    def __init__(self, data: bytes):
        self.data, self.at = data, 0

    def number(self) -> int:
        self.at += 4
        return struct.unpack_from("<I", self.data, self.at - 4)[0]

    def value(self) -> bytes:
        length = self.number()
        self.at += length
        assert self.at <= len(self.data)
        return self.data[self.at - length:self.at]

    def more(self) -> bool:
        return self.at < len(self.data)


def verify(apk: Path, certificate_file: Path) -> None:
    """Fails unless `apk` carries a v2 signature of its bytes by the key of `certificate_file`."""
    data = apk.read_bytes()
    end = data[-22:]
    signature, _disk, _start_disk, _here, _count, directory_size, directory_at, comment = struct.unpack("<IHHHHIIH", end)
    assert (signature, comment) == (0x06054B50, 0) and directory_at + directory_size == len(data) - 22
    assert data[directory_at - 16:directory_at] == b"APK Sig Block 42"
    size = struct.unpack_from("<Q", data, directory_at - 24)[0]
    block_at = directory_at - size - 8
    assert struct.unpack_from("<Q", data, block_at)[0] == size

    pairs, at = {}, block_at + 8
    while at < directory_at - 24:
        length, identifier = struct.unpack_from("<QI", data, at)
        pairs[identifier] = data[at + 12:at + 8 + length]
        at += 8 + length
    assert at == directory_at - 24
    signers = Reader(Reader(pairs[0x7109871A]).value())
    signer = Reader(signers.value())
    assert not signers.more()
    signed_data, signatures, public_key = signer.value(), Reader(signer.value()), signer.value()

    signed = Reader(signed_data)
    digest = Reader(Reader(signed.value()).value())
    certificate = Reader(signed.value()).value()
    assert signed.value() == b"" and not signed.more()
    stored = Reader(signatures.value())
    assert stored.number() == digest.number() == 0x0103

    expected = rsa_key.read_certificate(certificate_file)
    assert certificate == expected.der and public_key == expected.public_key_info and public_key in certificate
    value = stored.value()
    block = pow(int.from_bytes(value, "big"), expected.e, expected.n).to_bytes(len(value), "big")
    assert block.startswith(b"\x00\x01\xff\xff") and block.endswith(b"\x00" + bytes.fromhex("3031300d060960864801650304020105000420")
                                                                     + hashlib.sha256(signed_data).digest())

    # The end record is digested with the offset the directory had before the block came in
    unsigned_end = end[:16] + struct.pack("<I", block_at) + end[20:]
    chunks = []
    for section in (data[:block_at], data[directory_at:-22], unsigned_end):
        chunks += [hashlib.sha256(b"\xa5" + struct.pack("<I", len(part)) + part).digest()
                   for part in (section[start:start + 2**20] for start in range(0, len(section), 2**20))]
    assert digest.value() == hashlib.sha256(b"\x5a" + struct.pack("<I", len(chunks)) + b"".join(chunks)).digest()


def test_every_entry_reads_back_and_a_stored_one_is_aligned(apk):
    data = apk.read_bytes()

    with zipfile.ZipFile(apk) as archive:
        infos = {info.filename: info for info in archive.infolist()}
        assert archive.testzip() is None
        assert archive.read("lib/arm64-v8a/libgame.so") == LIBRARY and archive.read("assets/text.xml") == TEXT
        assert archive.read("assets/ün/ïcode name.json") == b"{}" * 100

    stored = {name for name, info in infos.items() if info.compress_type == zipfile.ZIP_STORED}
    assert stored == {"resources.arsc", "res/mipmap-mdpi/ic_launcher.png", "lib/arm64-v8a/libgame.so"}
    assert data_offset(data, infos["lib/arm64-v8a/libgame.so"]) % (16 * 1024) == 0
    assert all(data_offset(data, infos[name]) % 4 == 0 for name in stored)
    assert infos["assets/text.xml"].compress_size < len(TEXT) / 10
    assert {info.date_time for info in infos.values()} == {(1981, 1, 1, 0, 0, 0)}


def test_the_same_content_is_the_same_apk(tmp_path, key, apk):
    again = tmp_path / "again.apk"

    apk_file.write(again, entries(tmp_path), key.key, key.certificate)

    assert again.read_bytes() == apk.read_bytes()


def test_the_signature_holds_for_the_bytes_of_the_apk(apk, key):
    verify(apk, key.certificate)


@pytest.mark.parametrize("where", [lambda size: 40, lambda size: 1024 * 1024 + 7, lambda size: size - 30],
                         ids=["first chunk", "second chunk", "directory"])
def test_a_changed_byte_breaks_the_signature(apk, key, where):
    data = bytearray(apk.read_bytes())
    data[where(len(data))] ^= 1
    apk.write_bytes(data)

    with pytest.raises(AssertionError):
        verify(apk, key.certificate)


@pytest.mark.parametrize("name", ["", "/absolute", "a//b", "folder/", "../up", "a/./b", "a\\b", "nul\0", "x" * 70_000, "\udcff"],
                         ids=["empty", "absolute", "double", "folder", "up", "dot", "backslash", "nul", "long", "no text"])
def test_a_name_that_would_lead_elsewhere_is_refused(tmp_path, key, name):
    out = tmp_path / "game.apk"

    with pytest.raises(PackageError, match="cannot take a file named"):
        apk_file.write(out, [apk_file.Entry(name, b"")], key.key, key.certificate)

    assert not out.exists()


def test_a_repeated_name_is_refused(tmp_path, key):
    twice = [apk_file.Entry("a.txt", b"1"), apk_file.Entry("a.txt", b"2")]

    with pytest.raises(PackageError, match="a.txt twice"):
        apk_file.write(tmp_path / "game.apk", twice, key.key, key.certificate)

    assert not (tmp_path / "game.apk").exists()


@pytest.mark.parametrize("limit, value, reason", [("ZIP_LIMIT", 1000, "4 GB"), ("MAX_ENTRIES", 2, "fewer than")])
def test_what_would_need_zip64_is_refused(tmp_path, key, monkeypatch, limit, value, reason):
    monkeypatch.setattr(apk_file, limit, value)
    two = [apk_file.Entry("big.so", bytes(2000)), apk_file.Entry("other", b"")]

    with pytest.raises(PackageError, match=reason):
        apk_file.write(tmp_path / "game.apk", two, key.key, key.certificate)

    assert not (tmp_path / "game.apk").exists()


def test_a_certificate_of_another_key_signs_nothing(tmp_path, key):
    other = android_signing.signing_key(tmp_path / "other", log=lambda _line: None)

    with pytest.raises(PackageError, match="not the certificate of the key"):
        apk_file.write(tmp_path / "game.apk", [], key.key, other.certificate)

    assert not (tmp_path / "game.apk").exists()


def test_a_file_that_is_gone_leaves_no_apk(tmp_path, key):
    with pytest.raises(PackageError, match="cannot write"):
        apk_file.write(tmp_path / "game.apk", [apk_file.Entry("a", tmp_path / "gone")], key.key, key.certificate)

    assert not (tmp_path / "game.apk").exists()


class GivenUp(Exception):
    pass


@pytest.mark.parametrize("after", [0, 6], ids=["writing", "signing"])
def test_a_cancel_leaves_no_apk(tmp_path, key, after):
    calls = []

    def checkpoint():
        calls.append(None)
        if len(calls) > after:
            raise GivenUp

    source = write(tmp_path / "file", "x")

    with pytest.raises(GivenUp):
        apk_file.write(tmp_path / "game.apk", [apk_file.Entry(f"{index}.so", source) for index in range(6)], key.key, key.certificate,
                       checkpoint)

    assert not (tmp_path / "game.apk").exists()


def test_apksigner_and_zipalign_accept_the_apk(apk):
    try:
        tools = android_apk.find_tools(None)
    except android_apk.MissingTool as error:
        pytest.skip(str(error))

    def run(*command) -> str:
        result = subprocess.run([str(part) for part in command], capture_output=True, text=True, check=False)
        assert result.returncode == 0, result.stdout + result.stderr
        return result.stdout

    verified = run(tools.tool("apksigner"), "verify", "--verbose", "--min-sdk-version", "26", apk)
    run(tools.tool("zipalign"), "-c", "-P", android_apk.PAGE_ALIGN_KB, "4", apk)

    assert "Verified using v2 scheme (APK Signature Scheme v2): true" in verified
