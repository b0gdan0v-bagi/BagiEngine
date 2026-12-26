"""Writes an APK from a list of entries, aligned as `zipalign -P 16 4` leaves it, and signs it with APK Signature Scheme v2, with no
tool of the SDK or the JDK. Standard library only; what a phone asks of the two: tools/export/android/CLAUDE.md."""

from __future__ import annotations

import hashlib
import struct
import sys
import zlib
from collections.abc import Callable, Iterable, Iterator
from dataclasses import dataclass
from pathlib import Path
from typing import BinaryIO

ENGINE_DIR = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "mobile"))

import android_apk  # noqa: E402
import rsa_key  # noqa: E402
from package_desktop import PackageError  # noqa: E402

# The system maps a stored library straight from the APK, so it starts on a page of the largest size a phone has
LIBRARY_ALIGNMENT = int(android_apk.PAGE_ALIGN_KB) * 1024
STORED_ALIGNMENT = 4
LIBRARY_SUFFIX = ".so"
# The system reads the table of resources in place
STORED_NAMES = ("resources.arsc",)
# Pictures and sounds that are compressed already, which deflate would only make slower to open
STORED_SUFFIXES = (".png", ".jpg", ".jpeg", ".webp", ".gif", ".ktx2", ".ogg", ".opus", ".mp3", ".flac", ".aac", ".m4a", ".mp4",
                   ".webm")

# The fields of a zip without zip64, which is not written
ZIP_LIMIT = 0xFFFFFFFF
MAX_ENTRIES = 0xFFFF
MAX_NAME_BYTES = 0xFFFF
LOCAL_HEADER = struct.Struct("<IHHHHHIIIHH")
CENTRAL_HEADER = struct.Struct("<IHHHHHHIIIHHHHHII")
END_RECORD = struct.Struct("<IHHHHIIH")
LOCAL_SIGNATURE = 0x04034B50
CENTRAL_SIGNATURE = 0x02014B50
END_SIGNATURE = 0x06054B50
# Where a local header has its CRC and the two sizes, written once the data is
LOCAL_SIZES_AT = 14
ZIP_VERSION = 20
UTF8_NAME_FLAG = 0x0800
STORED = 0
DEFLATED = 8
# 1981-01-01 00:00 in the DOS form: the same content gives the same entries
DOS_TIME = 0
DOS_DATE = (1 << 9) | (1 << 5) | 1
# The extra field zipalign and apksigner pad with: its id, its size, the alignment, then zeros
ALIGNMENT_EXTRA_ID = 0xD935
ALIGNMENT_EXTRA = struct.Struct("<HHH")
EXTRA_HEADER_BYTES = 4

# APK Signature Scheme v2
SIGNATURE_BLOCK_ID = 0x7109871A
# RSASSA-PKCS1-v1_5 with SHA-256, over chunked SHA-256 digests of the content
SIGNATURE_ALGORITHM = 0x0103
SIGNING_BLOCK_MAGIC = b"APK Sig Block 42"
DIGEST_CHUNK = 1024 * 1024
CHUNK_PREFIX = b"\xa5"
DIGESTS_PREFIX = b"\x5a"


@dataclass(frozen=True)
class Entry:
    # The path in the APK, with forward slashes
    name: str
    # The bytes, or the file that holds them
    source: bytes | Path


@dataclass(frozen=True)
class _Written:
    name: bytes
    flags: int
    method: int
    crc: int
    size: int
    packed: int
    offset: int


def _encoded_name(name: str) -> bytes:
    if "\\" in name or "\0" in name or any(part in ("", ".", "..") for part in name.split("/")):
        raise PackageError(f"an APK cannot take a file named {name!r}")
    try:
        data = name.encode("utf-8")
    except UnicodeEncodeError:
        raise PackageError(f"an APK cannot take a file named {name!r}: its name is no text") from None
    if len(data) > MAX_NAME_BYTES:
        raise PackageError(f"an APK cannot take a file named {name[:80]!r}...: its name is too long")
    return data


def _alignment(name: str) -> int | None:
    """The alignment of a stored entry, None for one that is deflated."""
    lower = name.lower()
    if lower.endswith(LIBRARY_SUFFIX):
        return LIBRARY_ALIGNMENT
    if name in STORED_NAMES or lower.endswith(STORED_SUFFIXES):
        return STORED_ALIGNMENT
    return None


def _padding(data_at: int, alignment: int) -> bytes:
    """The extra field that moves data which would start at `data_at` to a multiple of `alignment`."""
    size = -data_at % alignment
    if not size:
        return b""
    while size < ALIGNMENT_EXTRA.size:
        size += alignment
    return ALIGNMENT_EXTRA.pack(ALIGNMENT_EXTRA_ID, size - EXTRA_HEADER_BYTES, alignment) + bytes(size - ALIGNMENT_EXTRA.size)


def _chunks(source: bytes | Path) -> Iterator[bytes]:
    if isinstance(source, bytes):
        yield source
        return
    with source.open("rb") as file:
        while chunk := file.read(DIGEST_CHUNK):
            yield chunk


def _check_fits(value: int) -> None:
    if value >= ZIP_LIMIT:
        raise PackageError("the APK would be 4 GB or more, which its format cannot hold")


def _write_entry(out: BinaryIO, entry: Entry, checkpoint: Callable[[], None]) -> _Written:
    name = _encoded_name(entry.name)
    flags = 0 if name.isascii() else UTF8_NAME_FLAG
    alignment = _alignment(entry.name)
    method = DEFLATED if alignment is None else STORED
    offset = out.tell()
    _check_fits(offset)
    extra = b"" if alignment is None else _padding(offset + LOCAL_HEADER.size + len(name), alignment)
    out.write(LOCAL_HEADER.pack(LOCAL_SIGNATURE, ZIP_VERSION, flags, method, DOS_TIME, DOS_DATE, 0, 0, 0, len(name), len(extra)))
    out.write(name)
    out.write(extra)
    start = out.tell()
    packer = None if method == STORED else zlib.compressobj(zlib.Z_DEFAULT_COMPRESSION, zlib.DEFLATED, -zlib.MAX_WBITS)
    crc = size = 0
    for chunk in _chunks(entry.source):
        checkpoint()
        crc = zlib.crc32(chunk, crc)
        size += len(chunk)
        out.write(packer.compress(chunk) if packer else chunk)
    if packer:
        out.write(packer.flush())
    end = out.tell()
    packed = end - start
    _check_fits(size)
    _check_fits(end)
    out.seek(offset + LOCAL_SIZES_AT)
    out.write(struct.pack("<III", crc, packed, size))
    out.seek(end)
    return _Written(name, flags, method, crc, size, packed, offset)


def _central_directory(entries: list[_Written]) -> bytes:
    return b"".join(CENTRAL_HEADER.pack(CENTRAL_SIGNATURE, ZIP_VERSION, ZIP_VERSION, entry.flags, entry.method, DOS_TIME, DOS_DATE,
                                        entry.crc, entry.packed, entry.size, len(entry.name), 0, 0, 0, 0, 0, entry.offset)
                    + entry.name for entry in entries)


def _end_record(count: int, directory_size: int, directory_at: int) -> bytes:
    return END_RECORD.pack(END_SIGNATURE, 0, 0, count, count, directory_size, directory_at, 0)


# --- the signature -----------------------------------------------------------------------------------------


def _chunk_digest(chunk: bytes) -> bytes:
    return hashlib.sha256(CHUNK_PREFIX + struct.pack("<I", len(chunk)) + chunk).digest()


def _content_digest(apk: Path, entries_size: int, sections: tuple[bytes, ...], checkpoint: Callable[[], None]) -> bytes:
    """The digest of v2 over the first `entries_size` bytes of `apk` and then `sections`; no chunk crosses from one to the next."""
    digests = []
    with apk.open("rb") as file:
        left = entries_size
        while left:
            checkpoint()
            chunk = file.read(min(left, DIGEST_CHUNK))
            if not chunk:
                raise PackageError(f"{apk} became shorter while it was signed")
            left -= len(chunk)
            digests.append(_chunk_digest(chunk))
    for section in sections:
        digests.extend(_chunk_digest(section[start:start + DIGEST_CHUNK]) for start in range(0, len(section), DIGEST_CHUNK))
    return hashlib.sha256(DIGESTS_PREFIX + struct.pack("<I", len(digests)) + b"".join(digests)).digest()


def _prefixed(*parts: bytes) -> bytes:
    """The parts as one value of the block: a length of 32 bits before them."""
    data = b"".join(parts)
    return struct.pack("<I", len(data)) + data


def _signing_block(digest: bytes, key: rsa_key.PrivateKey, certificate: rsa_key.Certificate) -> bytes:
    algorithm = struct.pack("<I", SIGNATURE_ALGORITHM)
    signed_data = b"".join((_prefixed(_prefixed(algorithm, _prefixed(digest))),  # digests
                            _prefixed(_prefixed(certificate.der)),  # certificates
                            _prefixed()))  # no additional attributes
    signatures = _prefixed(_prefixed(algorithm, _prefixed(rsa_key.sign(key, signed_data))))
    signer = _prefixed(_prefixed(signed_data), signatures, _prefixed(certificate.public_key_info))
    value = _prefixed(signer)
    pair = struct.pack("<QI", len(value) + 4, SIGNATURE_BLOCK_ID) + value
    # The size leaves out its own first copy
    size = struct.pack("<Q", len(pair) + 8 + len(SIGNING_BLOCK_MAGIC))
    return size + pair + size + SIGNING_BLOCK_MAGIC


# --- the APK -----------------------------------------------------------------------------------------------


def write(apk: Path, entries: Iterable[Entry], key_file: Path, certificate_file: Path,
          checkpoint: Callable[[], None] = lambda: None) -> None:
    """Makes `apk` of `entries`, in their order, signed with the PKCS#8 key and PEM certificate of the two files. `checkpoint` is
    called between the pieces and raises to give the export up. Whatever fails or raises, no `apk` is left."""
    key = rsa_key.read_private_key(key_file)
    certificate = rsa_key.read_certificate(certificate_file)
    if (key.n, key.e) != (certificate.n, certificate.e):
        raise PackageError(f"{certificate_file} is not the certificate of the key in {key_file}")
    entries = list(entries)
    if len(entries) >= MAX_ENTRIES:
        raise PackageError(f"an APK holds fewer than {MAX_ENTRIES} files, not {len(entries)}")
    seen = set()
    for entry in entries:
        _encoded_name(entry.name)
        if entry.name in seen:
            raise PackageError(f"the APK would hold {entry.name} twice")
        seen.add(entry.name)
    done = False
    try:
        with apk.open("wb") as out:
            written = [_write_entry(out, entry, checkpoint) for entry in entries]
            entries_size = out.tell()
        directory = _central_directory(written)
        # Signed as if the block were not there: the end record then says the directory starts where the block will
        digest = _content_digest(apk, entries_size, (directory, _end_record(len(written), len(directory), entries_size)), checkpoint)
        block = _signing_block(digest, key, certificate)
        directory_at = entries_size + len(block)
        _check_fits(directory_at + len(directory))
        with apk.open("ab") as out:
            out.write(block + directory + _end_record(len(written), len(directory), directory_at))
        done = True
    except OSError as error:
        raise PackageError(f"cannot write {apk}: {error}") from error
    finally:
        if not done:
            apk.unlink(missing_ok=True)
