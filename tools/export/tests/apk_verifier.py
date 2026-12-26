"""A reader of an APK's v2 signature block, for the tests of the writers and for the smoke of the editor's export
(tools/player/tests/app_smoke.py), which runs without pytest. rsa_key.py of tools/export must be on the path."""

import hashlib
import struct
from pathlib import Path

import rsa_key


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
