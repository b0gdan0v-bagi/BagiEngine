"""The PNG chunk the engine's Python tools write (`tools/common/CLAUDE.md`). Standard library only."""

from __future__ import annotations

import struct
import zlib


def chunk(kind: bytes, data: bytes) -> bytes:
    """A chunk of a PNG file: the length, the four bytes of `kind`, `data` and the CRC of the last two."""
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
