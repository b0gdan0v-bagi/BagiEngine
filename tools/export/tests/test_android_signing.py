"""rsa_key.py and android_signing.py: the key and certificate are what a signer reads, made once, kept, never replaced or half made.
Every key here is made in a temp folder; the person's real key folder is never read."""

import base64
import dataclasses
import datetime
import hashlib
import os
import shutil
import stat
import subprocess
from pathlib import Path

import pytest

from export_support import FakeGame, TARGET, tree, write

import android_signing
import export
import rsa_key
from package_desktop import PackageError

posix_modes = pytest.mark.skipif(os.name == "nt", reason="Windows has no file modes to check")
openssl = pytest.mark.skipif(not shutil.which("openssl"), reason="no openssl")


def make(folder: Path, log: list[str] | None = None):
    lines = [] if log is None else log
    return android_signing.signing_key(folder, log=lines.append)


@pytest.fixture(scope="module")
def made(tmp_path_factory):
    """One key of the export's own for the tests that only read it."""
    return make(tmp_path_factory.mktemp("made") / "key")


def recovered(signature: bytes, certificate: rsa_key.Certificate) -> bytes:
    """What the signature holds under the public key of the certificate."""
    return pow(int.from_bytes(signature, "big"), certificate.e, certificate.n).to_bytes(len(signature), "big")


def test_the_first_call_makes_the_key_and_every_later_one_signs_with_it(tmp_path):
    folder = tmp_path / "data" / "BagiEngine" / "android-signing"
    log = []

    key = make(folder, log)
    before = tree(folder)
    again = make(folder, log)

    assert key == again and key.key == folder / "key.pk8" and key.certificate == folder / "cert.pem"
    assert tree(folder) == before and set(before) == {"key.pk8", "cert.pem"}
    assert str(folder) in log[0] and "keep a copy of this folder" in log[0]
    assert str(folder) in log[1] and "keep a copy" not in log[1]
    assert os.listdir(folder.parent) == ["android-signing"]


def test_the_made_key_and_certificate_read_back_and_sign(made):
    key = rsa_key.read_private_key(made.key)
    certificate = rsa_key.read_certificate(made.certificate)

    signature = rsa_key.sign(key, b"signed data")

    assert (certificate.n, certificate.e) == (key.n, key.e) == (key.p * key.q, 65537)
    assert key.n.bit_length() == 2048 and len(signature) == 256
    assert certificate.public_key_info == rsa_key.public_key_info(key.n, key.e)
    assert certificate.public_key_info in certificate.der
    block = recovered(signature, certificate)
    # PKCS#1 v1.5: the padding, then DigestInfo of SHA-256, then the digest
    assert block.startswith(b"\x00\x01\xff\xff")
    assert block.endswith(bytes.fromhex("3031300d060960864801650304020105000420") + hashlib.sha256(b"signed data").digest())


def test_a_damaged_key_signs_nothing(made):
    key = rsa_key.read_private_key(made.key)
    damaged = dataclasses.replace(key, dp=key.dp + 2)

    with pytest.raises(PackageError, match="does not verify"):
        rsa_key.sign(damaged, b"signed data")


@pytest.mark.parametrize("contents", [b"", b"not a key", b"\x30\x82\xff\xff\x02\x01\x00", b"\x30\x03\x02\x01\x05", b"\x30\x02\x02\x84"],
                         ids=["empty", "text", "cut", "version", "short length"])
def test_a_malformed_key_or_certificate_is_refused(tmp_path, contents):
    path = tmp_path / "file"
    path.write_bytes(contents)
    wrapped = write(tmp_path / "cert.pem", f"-----BEGIN CERTIFICATE-----\n{base64.b64encode(contents).decode()}\n-----END CERTIFICATE-----\n")

    with pytest.raises(PackageError, match="not an unencrypted PKCS#8 RSA private key"):
        rsa_key.read_private_key(path)
    for certificate in (path, wrapped):
        with pytest.raises(PackageError, match="not a PEM certificate"):
            rsa_key.read_certificate(certificate)


def test_the_refusal_of_a_damaged_key_holds_no_byte_of_it(tmp_path, made):
    data = made.key.read_bytes()
    path = tmp_path / "key.pk8"
    path.write_bytes(data[:len(data) // 2])

    with pytest.raises(PackageError) as failure:
        rsa_key.read_private_key(path)

    assert str(failure.value) == f"{path} is not an unencrypted PKCS#8 RSA private key: the data ends early"
    assert repr(rsa_key.read_private_key(made.key)).startswith("<")


@pytest.mark.parametrize("year, tag, text", [(2019, 0x17, "491228120000Z"), (2020, 0x18, "20501228120000Z")])
def test_a_date_from_2050_on_is_written_in_full(made, year, tag, text):
    key = rsa_key.read_private_key(made.key)
    now = datetime.datetime(year, 12, 28, 12, tzinfo=datetime.timezone.utc)
    days = (datetime.datetime(year + 30, 12, 28, 12, tzinfo=datetime.timezone.utc) - now).days

    der = rsa_key.certificate_der(key, "Someone", days, now)

    assert bytes((tag, len(text))) + text.encode() in der


@openssl
def test_openssl_accepts_the_key_the_certificate_and_a_signature(tmp_path, made):
    def run(*arguments) -> str:
        result = subprocess.run(["openssl", *map(str, arguments)], capture_output=True, text=True, check=False)
        assert result.returncode == 0, result.stdout + result.stderr
        return result.stdout + result.stderr

    data, signature, public = tmp_path / "data", tmp_path / "signature", tmp_path / "public.pem"
    data.write_bytes(b"signed data")
    signature.write_bytes(rsa_key.sign(rsa_key.read_private_key(made.key), data.read_bytes()))

    assert "RSA key ok" in run("rsa", "-inform", "DER", "-in", made.key, "-check", "-noout")
    assert "CN=BagiEngine Android signing" in run("x509", "-in", made.certificate, "-noout", "-subject", "-nameopt", "RFC2253")
    public.write_text(run("x509", "-in", made.certificate, "-noout", "-pubkey"))
    assert "Verified OK" in run("dgst", "-sha256", "-verify", public, "-signature", signature, data)
    run("verify", "-CAfile", made.certificate, made.certificate)


@posix_modes
def test_the_key_is_readable_by_its_owner_alone(tmp_path):
    folder = tmp_path / "key"

    make(folder)

    assert stat.S_IMODE(folder.stat().st_mode) == 0o700
    assert stat.S_IMODE((folder / "key.pk8").stat().st_mode) == 0o600


def test_an_empty_folder_that_is_there_takes_the_key(tmp_path):
    folder = tmp_path / "key"
    folder.mkdir()

    make(folder)

    assert set(tree(folder)) == {"key.pk8", "cert.pem"}


@pytest.mark.parametrize("present, missing", [("key.pk8", "cert.pem"), ("cert.pem", "key.pk8")])
def test_half_a_key_is_refused_and_not_made_whole(tmp_path, present, missing):
    folder = tmp_path / "key"
    write(folder / present, "the old one")

    with pytest.raises(PackageError, match=f"has {present} but no {missing}"):
        make(folder)

    assert tree(folder) == {present: b"the old one"}


@pytest.mark.skipif(os.name == "nt", reason="making a link needs a right of its own on Windows")
def test_links_to_a_key_on_a_missing_disk_are_a_key_and_not_replaced(tmp_path):
    folder = tmp_path / "key"
    folder.mkdir()
    for name in ("key.pk8", "cert.pem"):
        (folder / name).symlink_to(tmp_path / "unmounted" / name)

    assert make(folder) == android_signing.existing_key(folder)

    assert all((folder / name).is_symlink() for name in ("key.pk8", "cert.pem"))


@pytest.mark.skipif(os.name == "nt" or getattr(os, "geteuid", lambda: 0)() == 0, reason="needs file modes that hold for this user")
def test_a_key_folder_that_cannot_be_looked_into_is_refused(tmp_path):
    folder = tmp_path / "key"
    folder.mkdir()
    folder.chmod(0)
    try:
        with pytest.raises(PackageError, match="cannot look for your signing key"):
            android_signing.existing_key(folder)
    finally:
        folder.chmod(0o700)


def test_a_folder_that_holds_other_things_takes_no_new_key(tmp_path):
    folder = tmp_path / "key"
    write(folder / "notes.txt", "mine")

    with pytest.raises(PackageError, match="empty or not there"):
        make(folder)

    assert tree(folder) == {"notes.txt": b"mine"} and os.listdir(tmp_path) == ["key"]


def test_a_file_that_cannot_be_written_leaves_nothing(tmp_path, monkeypatch):
    write_private = android_signing._write_private

    def full_disk(path, data):
        if path.name == "cert.pem":
            raise OSError(28, "No space left on device")
        write_private(path, data)

    monkeypatch.setattr(android_signing, "_write_private", full_disk)
    folder, log = tmp_path / "data" / "key", []

    with pytest.raises(PackageError, match="cannot make your signing key"):
        make(folder, log)

    assert not log and os.listdir(folder.parent) == []


def test_a_key_another_export_made_in_the_meantime_is_kept(tmp_path, monkeypatch):
    folder = tmp_path / "key"
    generate_key = rsa_key.generate_key

    def racing():
        write(folder / "key.pk8", "theirs")
        write(folder / "cert.pem", "theirs too")
        return generate_key()

    monkeypatch.setattr(rsa_key, "generate_key", racing)
    log = []

    make(folder, log)

    assert tree(folder) == {"key.pk8": b"theirs", "cert.pem": b"theirs too"}
    assert "keep a copy" not in log[0]


@pytest.mark.parametrize("platform_name", ["desktop", "web"])
def test_no_export_replaces_a_folder_that_holds_the_key(tmp_path, capsys, monkeypatch, platform_name):
    game = FakeGame(tmp_path)
    out = tmp_path / "package"
    write(out / "bagi-package.txt", "Game\n")
    write(out / "keys" / "key.pk8", "key")
    write(out / "keys" / "cert.pem", "certificate")
    monkeypatch.setenv("BAGI_ANDROID_KEY_DIR", str(out / "keys"))
    before = tree(out)

    def runner(command, cwd, env, cancel):
        raise AssertionError(f"ran {command}")

    code = export.main(["build", "--project", str(game.project), "--target", TARGET, "--config", "release", "--platform", platform_name,
                        "--out", str(out)], runner=runner, system="Darwin", emsdk_dir=tmp_path / "no sdk")

    assert code == 1 and "cannot lie in the output folder" in capsys.readouterr().out.splitlines()[-1]
    assert tree(out) == before


def test_a_key_folder_in_the_project_is_refused(tmp_path):
    project = tmp_path / "project"
    project.mkdir()

    with pytest.raises(PackageError, match="cannot lie in the project"):
        android_signing.check(project / "keys", project, tmp_path / "out")

    android_signing.check(tmp_path / "keys", project, tmp_path / "out")
    assert not (project / "keys").exists() and not (tmp_path / "keys").exists()


@pytest.mark.parametrize("replaced", ["out", "project"])
def test_a_key_folder_reached_through_a_linked_folder_is_refused(tmp_path, replaced):
    project, out = tmp_path / "project", tmp_path / "out"
    (tmp_path / replaced / "sub" / "keys").mkdir(parents=True)
    linked = tmp_path / "linked"
    try:
        linked.symlink_to(tmp_path / replaced / "sub", target_is_directory=True)
    except OSError:
        pytest.skip("no link can be made here")
    keys = linked / "keys"

    with pytest.raises(PackageError, match=f"cannot lie in the {'output folder' if replaced == 'out' else 'project'}"):
        android_signing.check(keys, project, out)
    if replaced == "out":
        with pytest.raises(PackageError, match="cannot lie in the output folder"):
            android_signing.check_output(keys, out)


@pytest.mark.parametrize("system, environment, folder", [
    ("Darwin", {}, "home/Library/Application Support/BagiEngine/android-signing"),
    ("Windows", {"APPDATA": "roaming"}, "roaming/BagiEngine/android-signing"),
    ("Windows", {}, "home/AppData/Roaming/BagiEngine/android-signing"),
    ("Linux", {}, "home/.local/share/BagiEngine/android-signing"),
])
def test_the_key_lies_in_the_data_of_the_person(system, environment, folder):
    assert android_signing.key_folder(environment, system, Path("home")) == Path(folder)


def test_the_variable_names_another_key_folder(tmp_path):
    folder = android_signing.key_folder({"BAGI_ANDROID_KEY_DIR": str(tmp_path / "mine")}, "Darwin", Path("home"))

    assert folder == (tmp_path / "mine").resolve()
