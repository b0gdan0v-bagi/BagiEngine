"""RSA for the signing of APKs: a new key pair and its self-signed certificate, the reading of a PKCS#8 key and a PEM certificate, and
PKCS#1 v1.5 signatures with SHA-256. Standard library only, so that a machine without a JDK can sign. The DER written and read here
is the subset the two files of a signing key hold (tools/export/android/CLAUDE.md, "The signing key"). No error text holds bytes of a
key."""

from __future__ import annotations

import base64
import binascii
import datetime
import hashlib
import math
import secrets
from dataclasses import dataclass
from pathlib import Path

from package_desktop import PackageError

MODULUS_BITS = 2048
PRIME_BITS = MODULUS_BITS // 2
PUBLIC_EXPONENT = 65537
# A composite passes a round with a chance below one in four
MILLER_RABIN_ROUNDS = 64
# FIPS 186: n of two primes nearer than this factors from its square root
MIN_PRIME_DISTANCE = 1 << (PRIME_BITS - 100)
# Candidates a prime below this divides are dropped without the slow test
SIEVE_LIMIT = 2000
SERIAL_BITS = 63
# RFC 5280: dates before this year are UTCTime, later ones GeneralizedTime
GENERALIZED_TIME_FROM_YEAR = 2050

TAG_INTEGER = 0x02
TAG_BIT_STRING = 0x03
TAG_OCTET_STRING = 0x04
TAG_NULL = 0x05
TAG_OID = 0x06
TAG_UTF8_STRING = 0x0C
TAG_UTC_TIME = 0x17
TAG_GENERALIZED_TIME = 0x18
TAG_SEQUENCE = 0x30
TAG_SET = 0x31
TAG_VERSION = 0xA0  # [0] of a certificate, left out for version 1
# A length of this and above takes the long form
LONG_LENGTH = 0x80

OID_RSA_ENCRYPTION = bytes.fromhex("2a864886f70d010101")
OID_SHA256_WITH_RSA = bytes.fromhex("2a864886f70d01010b")
OID_SHA256 = bytes.fromhex("608648016503040201")
OID_COMMON_NAME = bytes.fromhex("550403")

# 00 01 before the padding of 0xFF, 00 after it, and at least this much of the padding
MIN_SIGNATURE_PADDING = 8
PEM_BEGIN = "-----BEGIN CERTIFICATE-----"
PEM_END = "-----END CERTIFICATE-----"
PEM_LINE = 64

_SMALL_PRIMES = tuple(number for number in range(3, SIEVE_LIMIT, 2) if all(number % divisor for divisor in range(3, math.isqrt(number) + 1, 2)))


@dataclass(frozen=True, repr=False)  # no repr: nothing that prints a value may show the key
class PrivateKey:
    n: int
    e: int
    d: int
    p: int
    q: int
    dp: int
    dq: int
    q_inverse: int


@dataclass(frozen=True)
class Certificate:
    der: bytes
    # The DER of its SubjectPublicKeyInfo, and the key in it
    public_key_info: bytes
    n: int
    e: int


# --- DER ---------------------------------------------------------------------------------------------------


def _der(tag: int, content: bytes) -> bytes:
    length = len(content)
    if length < LONG_LENGTH:
        return bytes((tag, length)) + content
    size = (length.bit_length() + 7) // 8
    return bytes((tag, LONG_LENGTH | size)) + length.to_bytes(size, "big") + content


def _sequence(*items: bytes) -> bytes:
    return _der(TAG_SEQUENCE, b"".join(items))


def _integer(value: int) -> bytes:
    # One bit more than the value, so that the sign bit stays clear
    return _der(TAG_INTEGER, value.to_bytes(value.bit_length() // 8 + 1, "big"))


def _algorithm(oid: bytes) -> bytes:
    return _sequence(_der(TAG_OID, oid), _der(TAG_NULL, b""))


def _bit_string(content: bytes) -> bytes:
    return _der(TAG_BIT_STRING, b"\x00" + content)


class _Reader:
    """The values of DER bytes one after another; ValueError for anything that is not what was asked for."""

    def __init__(self, data: bytes):
        self.data = data
        self.at = 0

    def more(self) -> bool:
        return self.at < len(self.data)

    def peek(self) -> int:
        if not self.more():
            raise ValueError("the data ends early")
        return self.data[self.at]

    def whole(self, tag: int) -> tuple[bytes, bytes]:
        """The content of the next value, which has `tag`, and all its bytes with the header."""
        if self.peek() != tag:
            raise ValueError("an unexpected value")
        at = self.at + 1
        if at >= len(self.data):
            raise ValueError("the data ends early")
        length = self.data[at]
        at += 1
        if length & LONG_LENGTH:
            size = length ^ LONG_LENGTH
            if not size or at + size > len(self.data):
                raise ValueError("a bad length")
            length = int.from_bytes(self.data[at:at + size], "big")
            at += size
        if at + length > len(self.data):
            raise ValueError("the data ends early")
        start, self.at = self.at, at + length
        return self.data[at:self.at], self.data[start:self.at]

    def take(self, tag: int) -> bytes:
        return self.whole(tag)[0]

    def inside(self, tag: int = TAG_SEQUENCE) -> "_Reader":
        return _Reader(self.take(tag))

    def integer(self) -> int:
        content = self.take(TAG_INTEGER)
        if not content or content[0] & 0x80:
            raise ValueError("a number that is not positive")
        return int.from_bytes(content, "big")

    def rsa_algorithm(self) -> None:
        if self.inside().take(TAG_OID) != OID_RSA_ENCRYPTION:
            raise ValueError("not an RSA key")


def _rsa_public_key(info: _Reader) -> tuple[int, int]:
    """(n, e) of the content of a SubjectPublicKeyInfo."""
    info.rsa_algorithm()
    bits = info.take(TAG_BIT_STRING)
    if bits[:1] != b"\x00":
        raise ValueError("a bad public key")
    key = _Reader(bits[1:]).inside()
    return key.integer(), key.integer()


# --- the key -----------------------------------------------------------------------------------------------


def _is_probable_prime(candidate: int) -> bool:
    """Miller-Rabin with random bases, for an odd `candidate` above SIEVE_LIMIT."""
    odd, twos = candidate - 1, 0
    while not odd & 1:
        odd >>= 1
        twos += 1
    for _ in range(MILLER_RABIN_ROUNDS):
        x = pow(secrets.randbelow(candidate - 3) + 2, odd, candidate)
        if x in (1, candidate - 1):
            continue
        for _ in range(twos - 1):
            x = x * x % candidate
            if x == candidate - 1:
                break
        else:
            return False
    return True


def _prime() -> int:
    """A prime of PRIME_BITS with its two top bits set, so that a product of two has MODULUS_BITS, and fit for the public exponent."""
    while True:
        candidate = secrets.randbits(PRIME_BITS) | (0b11 << (PRIME_BITS - 2)) | 1
        if any(candidate % prime == 0 for prime in _SMALL_PRIMES):
            continue
        if math.gcd(PUBLIC_EXPONENT, candidate - 1) == 1 and _is_probable_prime(candidate):
            return candidate


def generate_key() -> PrivateKey:
    while True:
        p, q = _prime(), _prime()
        if abs(p - q) <= MIN_PRIME_DISTANCE:
            continue
        d = pow(PUBLIC_EXPONENT, -1, math.lcm(p - 1, q - 1))
        # FIPS 186: a short private exponent can be found
        if d.bit_length() > PRIME_BITS:
            return PrivateKey(p * q, PUBLIC_EXPONENT, d, p, q, d % (p - 1), d % (q - 1), pow(q, -1, p))


def private_key_der(key: PrivateKey) -> bytes:
    """PKCS#8, unencrypted."""
    numbers = (0, key.n, key.e, key.d, key.p, key.q, key.dp, key.dq, key.q_inverse)
    rsa = _sequence(*(_integer(number) for number in numbers))
    return _sequence(_integer(0), _algorithm(OID_RSA_ENCRYPTION), _der(TAG_OCTET_STRING, rsa))


def public_key_info(n: int, e: int) -> bytes:
    """The DER of a SubjectPublicKeyInfo."""
    return _sequence(_algorithm(OID_RSA_ENCRYPTION), _bit_string(_sequence(_integer(n), _integer(e))))


def read_private_key(path: Path) -> PrivateKey:
    """An unencrypted PKCS#8 RSA key."""
    data = _read(path)
    try:
        outer = _Reader(data).inside()
        if outer.take(TAG_INTEGER) != b"\x00":
            raise ValueError("an unknown version")
        outer.rsa_algorithm()
        rsa = _Reader(outer.take(TAG_OCTET_STRING)).inside()
        # Version 1 would be a key of more than two primes
        if rsa.take(TAG_INTEGER) != b"\x00":
            raise ValueError("an unknown version")
        return PrivateKey(*(rsa.integer() for _ in range(8)))
    except ValueError as error:
        raise PackageError(f"{path} is not an unencrypted PKCS#8 RSA private key: {error}") from None


# --- the certificate ---------------------------------------------------------------------------------------


def _time(moment: datetime.datetime) -> bytes:
    if moment.year < GENERALIZED_TIME_FROM_YEAR:
        return _der(TAG_UTC_TIME, moment.strftime("%y%m%d%H%M%SZ").encode("ascii"))
    return _der(TAG_GENERALIZED_TIME, moment.strftime("%Y%m%d%H%M%SZ").encode("ascii"))


def certificate_der(key: PrivateKey, common_name: str, days: int, now: datetime.datetime | None = None) -> bytes:
    """A certificate of `key` signed by itself, of version 1 (it has no extensions), valid from `now` for `days`."""
    begin = (now or datetime.datetime.now(datetime.timezone.utc)).replace(microsecond=0)
    name = _sequence(_der(TAG_SET, _sequence(_der(TAG_OID, OID_COMMON_NAME), _der(TAG_UTF8_STRING, common_name.encode("utf-8")))))
    body = _sequence(_integer(secrets.randbits(SERIAL_BITS) | 1), _algorithm(OID_SHA256_WITH_RSA), name,
                     _sequence(_time(begin), _time(begin + datetime.timedelta(days=days))), name, public_key_info(key.n, key.e))
    return _sequence(body, _algorithm(OID_SHA256_WITH_RSA), _bit_string(sign(key, body)))


def certificate_pem(der: bytes) -> str:
    text = base64.b64encode(der).decode("ascii")
    lines = [text[start:start + PEM_LINE] for start in range(0, len(text), PEM_LINE)]
    return "\n".join([PEM_BEGIN, *lines, PEM_END, ""])


def read_certificate(path: Path) -> Certificate:
    """The first certificate of a PEM file."""
    data = _read(path)
    try:
        text = data.decode("ascii")
        start = text.find(PEM_BEGIN)
        end = text.find(PEM_END, start + 1)
        if start < 0 or end < 0:
            raise ValueError("no PEM certificate in it")
        der = base64.b64decode("".join(text[start + len(PEM_BEGIN):end].split()), validate=True)
        body = _Reader(der).inside().inside()
        if body.peek() == TAG_VERSION:
            body.take(TAG_VERSION)
        body.integer()
        for _ in ("signature algorithm", "issuer", "validity", "subject"):
            body.take(TAG_SEQUENCE)
        content, info = body.whole(TAG_SEQUENCE)
        n, e = _rsa_public_key(_Reader(content))
    except (ValueError, binascii.Error) as error:
        raise PackageError(f"{path} is not a PEM certificate of an RSA key: {error}") from None
    return Certificate(der, info, n, e)


def _read(path: Path) -> bytes:
    try:
        return path.read_bytes()
    except OSError as error:
        raise PackageError(f"cannot read {path}: {error.strerror}") from error


# --- signing -----------------------------------------------------------------------------------------------


def sign(key: PrivateKey, data: bytes) -> bytes:
    """The PKCS#1 v1.5 signature of the SHA-256 of `data`, checked with the public key before it is returned."""
    size = (key.n.bit_length() + 7) // 8
    digest = _sequence(_algorithm(OID_SHA256), _der(TAG_OCTET_STRING, hashlib.sha256(data).digest()))
    padding = size - len(digest) - 3
    if padding < MIN_SIGNATURE_PADDING:
        raise PackageError("the signing key is too short to sign with SHA-256")
    message = int.from_bytes(b"\x00\x01" + b"\xff" * padding + b"\x00" + digest, "big")
    try:
        # The two halves by the Chinese remainder theorem, several times faster than the whole exponent
        low = pow(message % key.q, key.dq, key.q)
        high = pow(message % key.p, key.dp, key.p)
        signature = low + key.q * (key.q_inverse * (high - low) % key.p)
        valid = pow(signature, key.e, key.n) == message
    except (ValueError, ZeroDivisionError):
        valid = False
    # A damaged key file gives a signature no phone accepts, and a faulty half gives the key away
    if not valid:
        raise PackageError("the signing key does not verify its own signature: the key file is damaged")
    return signature.to_bytes(size, "big")
