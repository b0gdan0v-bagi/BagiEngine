"""The person's own key for the APKs of their projects, made by the first export outside every project and used by every later one.
Standard library only; the files and why they are these: tools/export/android/CLAUDE.md."""

from __future__ import annotations

import os
import platform
import sys
import tempfile
from collections.abc import Callable, Mapping
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "mobile"))

import android_apk  # noqa: E402
import package_desktop  # noqa: E402
import rsa_key  # noqa: E402
from package_desktop import PackageError  # noqa: E402

# Its own folder for the key, instead of the one in the person's data
KEY_DIR_VARIABLE = "BAGI_ANDROID_KEY_DIR"
# Below the person's data; the name is reserved (data_project.RESERVED_NAMES), or an app of that name would write beside the key
KEY_FOLDER = Path("BagiEngine") / "android-signing"
KEY_NAME = "key.pk8"
CERTIFICATE_NAME = "cert.pem"
# An installed app takes updates only from the key it was installed with, so the certificate has to outlive every app
VALIDITY_DAYS = 10950
SUBJECT_NAME = "BagiEngine Android signing"
STAGE_PREFIX = ".android-signing-"


def key_folder(environment: Mapping[str, str] | None = None, system: str | None = None, home: Path | None = None) -> Path:
    """Where the key lies, or will: KEY_DIR_VARIABLE, else KEY_FOLDER in the person's data of the system."""
    environment = os.environ if environment is None else environment
    override = environment.get(KEY_DIR_VARIABLE)
    if override:
        return Path(override).expanduser().resolve()
    home = home or Path.home()
    system = system or platform.system()
    if system == "Darwin":
        base = home / "Library" / "Application Support"
    elif system == "Windows":
        base = Path(environment.get("APPDATA") or home / "AppData" / "Roaming")
    else:
        base = home / ".local" / "share"
    return base / KEY_FOLDER


def _is_there(file: Path) -> bool:
    """As `FindKeyFile` of ExportSigningKey.cpp: a link that leads nowhere is the person's key all the same, and a folder that cannot be
    looked into raises (`Path.exists` follows the link, and on newer Pythons takes such a folder for a "no")."""
    try:
        os.lstat(file)
    except (FileNotFoundError, NotADirectoryError):
        return False
    return True


def existing_key(folder: Path) -> android_apk.KeyFiles | None:
    """The key in `folder`, None when there is none yet. PackageError for half of one, which is never made whole with a new key."""
    key, certificate = folder / KEY_NAME, folder / CERTIFICATE_NAME
    try:
        has_key, has_certificate = _is_there(key), _is_there(certificate)
    except OSError as error:
        raise PackageError(f"cannot look for your signing key in {folder}: {error.strerror}") from error
    if has_key and has_certificate:
        return android_apk.KeyFiles(key, certificate)
    if has_key or has_certificate:
        there, missing = (KEY_NAME, CERTIFICATE_NAME) if has_key else (CERTIFICATE_NAME, KEY_NAME)
        raise PackageError(f"{folder} has {there} but no {missing}, and a signing key is both: put {missing} back from your copy of the "
                           f"folder. Without a copy, remove the folder for a new key; an app signed with the old one then gets no more updates")
    return None


def check_output(folder: Path, out: Path) -> None:
    """Refuses an output folder whose replacement would remove the key folder `folder`, whatever is exported into it."""
    for replaced in package_desktop.replaced_folders(out):
        if package_desktop.is_within(folder, replaced):
            raise PackageError(f"the signing key cannot lie in the output folder: {folder} is inside {replaced}, which the export "
                               f"removes ({KEY_DIR_VARIABLE} names it)")


def check(folder: Path, project: Path, out: Path) -> None:
    """Refuses before anything is built a key folder no export into `out` can sign from; nothing is made or written."""
    if package_desktop.is_within(folder, project):
        raise PackageError(f"the signing key cannot lie in the project: {folder} is inside {project} ({KEY_DIR_VARIABLE} names it)")
    check_output(folder, out)
    existing_key(folder)


def _write_private(path: Path, data: bytes) -> None:
    """A new file that only its owner reads, from its first byte on."""
    descriptor = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, "O_BINARY", 0), 0o600)
    with os.fdopen(descriptor, "wb") as file:
        file.write(data)


def _make(folder: Path) -> bool:
    """Makes the key in `folder`, both files at once or nothing; False when another export made one there in the meantime."""
    key = rsa_key.generate_key()
    certificate = rsa_key.certificate_pem(rsa_key.certificate_der(key, SUBJECT_NAME, VALIDITY_DAYS))
    try:
        folder.parent.mkdir(parents=True, exist_ok=True)
        # Beside the key folder, so that a rename puts it in place
        with tempfile.TemporaryDirectory(prefix=STAGE_PREFIX, dir=folder.parent) as stage:
            staged = Path(stage) / "key"
            staged.mkdir()
            staged.chmod(0o700)
            _write_private(staged / KEY_NAME, rsa_key.private_key_der(key))
            _write_private(staged / CERTIFICATE_NAME, certificate.encode("ascii"))
            try:
                if folder.is_dir():
                    folder.rmdir()  # Windows renames onto no folder; one that holds anything stays
                staged.rename(folder)
            except OSError as error:
                if existing_key(folder):
                    return False
                raise PackageError(f"cannot put your signing key into {folder}: a new key needs a folder that is empty or not there yet "
                                   f"({error.strerror})") from error
    except OSError as error:
        raise PackageError(f"cannot make your signing key in {folder}: {error}") from error
    return True


def signing_key(folder: Path, *, log: Callable[[str], None] = print) -> android_apk.KeyFiles:
    """The key of `folder`, made there when there is none; one that is there is never replaced. `log` gets the line that tells the
    person where it lies."""
    if not existing_key(folder) and _make(folder):
        log(f"android: made your signing key in {folder}: keep a copy of this folder: without it no update installs over an app "
            f"signed with it")
    else:
        log(f"android: signing with your key in {folder}")
    return existing_key(folder)
