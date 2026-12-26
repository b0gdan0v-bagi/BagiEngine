"""The person's own key for the APKs of their projects, made by the first export outside every project and used by every later one.
Standard library only; the files and why they are these: tools/export/android/CLAUDE.md."""

from __future__ import annotations

import os
import platform
import secrets
import subprocess
import sys
import tempfile
from collections.abc import Callable, Mapping, Sequence
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "mobile"))

import android_apk  # noqa: E402
import package_desktop  # noqa: E402
from package_desktop import PackageError  # noqa: E402

# Its own folder for the key, instead of the one in the person's data
KEY_DIR_VARIABLE = "BAGI_ANDROID_KEY_DIR"
# Below the person's data; the name is reserved (data_project.RESERVED_NAMES), or an app of that name would write beside the key
KEY_FOLDER = Path("BagiEngine") / "android-signing"
KEY_NAME = "key.pk8"
CERTIFICATE_NAME = "cert.pem"
KEY_BITS = 2048
# An installed app takes updates only from the key it was installed with, so the certificate has to outlive every app
VALIDITY_DAYS = 10950
ALIAS = "bagi"
SUBJECT = "CN=BagiEngine Android signing"
PASSWORD_VARIABLE = "BAGI_ANDROID_KEY_PASS"
EXPORT_PROGRAM = Path(__file__).resolve().parent / "android" / "ExportKey.java"
STAGE_PREFIX = ".android-signing-"

# Runs a command with these variables on top of the environment
Runner = Callable[[Sequence[str], Mapping[str, str]], subprocess.CompletedProcess]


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


def existing_key(folder: Path) -> android_apk.KeyFiles | None:
    """The key in `folder`, None when there is none yet. PackageError for half of one, which is never made whole with a new key."""
    key, certificate = folder / KEY_NAME, folder / CERTIFICATE_NAME
    try:
        has_key, has_certificate = key.exists(), certificate.exists()
    except OSError as error:
        raise PackageError(f"cannot look for your signing key in {folder}: {error.strerror}") from error
    if has_key and has_certificate:
        return android_apk.KeyFiles(key, certificate)
    if has_key or has_certificate:
        there, missing = (KEY_NAME, CERTIFICATE_NAME) if has_key else (CERTIFICATE_NAME, KEY_NAME)
        raise PackageError(f"{folder} has {there} but no {missing}, and a signing key is both: put {missing} back from your copy of the "
                           f"folder. Without a copy, remove the folder for a new key; an app signed with the old one then gets no more updates")
    return None


def check(folder: Path, project: Path, out: Path) -> None:
    """Refuses before anything is built a key folder no export into `out` can sign from; nothing is made or written."""
    if package_desktop.is_within(folder, project):
        raise PackageError(f"the signing key cannot lie in the project: {folder} is inside {project} ({KEY_DIR_VARIABLE} names it)")
    for replaced in package_desktop.replaced_folders(out):
        if package_desktop.is_within(folder, replaced):
            raise PackageError(f"the signing key cannot lie in the output folder: {folder} is inside {replaced}, which the export "
                               f"removes ({KEY_DIR_VARIABLE} names it)")
    existing_key(folder)


def _run(command: Sequence[str], variables: Mapping[str, str]) -> subprocess.CompletedProcess:
    return subprocess.run(list(command), capture_output=True, text=True, errors="replace", check=False, stdin=subprocess.DEVNULL,
                          env=dict(os.environ, **variables))


def _tool(command: list[str], password: str, runner: Runner) -> None:
    program = Path(command[0]).name
    try:
        result = runner(command, {PASSWORD_VARIABLE: password})
    except OSError as error:
        raise PackageError(f"cannot run {program} to make your signing key: {error.strerror}") from error
    if result.returncode != 0:
        output = ((result.stdout or "") + (result.stderr or "")).replace(password, "***")
        raise PackageError(f"{program} failed ({result.returncode}) while making your signing key: {output.strip()[-2000:]}")


def _make(folder: Path, keytool: str, java: str, runner: Runner) -> bool:
    """Makes the key in `folder`, both files at once or nothing; False when another export made one there in the meantime."""
    # Of this run alone: it guards the keystore only while that exists, in a temp folder
    password = secrets.token_urlsafe(32)
    try:
        folder.parent.mkdir(parents=True, exist_ok=True)
        # The second one is beside the key folder, so that a rename puts it in place
        with tempfile.TemporaryDirectory() as temp, tempfile.TemporaryDirectory(prefix=STAGE_PREFIX, dir=folder.parent) as stage:
            keystore = Path(temp) / "key.p12"
            _tool([keytool, "-genkeypair", "-keystore", str(keystore), "-storetype", "PKCS12", "-storepass:env", PASSWORD_VARIABLE,
                   "-alias", ALIAS, "-keyalg", "RSA", "-keysize", str(KEY_BITS), "-validity", str(VALIDITY_DAYS), "-dname", SUBJECT],
                  password, runner)
            staged = Path(stage) / "key"
            staged.mkdir()
            staged.chmod(0o700)
            _tool([java, str(EXPORT_PROGRAM), str(keystore), ALIAS, PASSWORD_VARIABLE, str(staged / KEY_NAME),
                   str(staged / CERTIFICATE_NAME)], password, runner)
            for name in (KEY_NAME, CERTIFICATE_NAME):
                if not (staged / name).is_file():
                    raise PackageError(f"{Path(java).name} made no {name}, so there is no signing key")
            (staged / KEY_NAME).chmod(0o600)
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


def signing_key(folder: Path, *, keytool: str, java: str, runner: Runner | None = None,
                log: Callable[[str], None] = print) -> android_apk.KeyFiles:
    """The key of `folder`, made by the JDK's `keytool` and `java` when there is none; one that is there is never replaced. `log`
    gets the line that tells the person where it lies."""
    if not existing_key(folder) and _make(folder, keytool, java, runner or _run):
        log(f"android: made your signing key in {folder}: keep a copy of this folder: without it no update installs over an app "
            f"signed with it")
    else:
        log(f"android: signing with your key in {folder}")
    return existing_key(folder)
