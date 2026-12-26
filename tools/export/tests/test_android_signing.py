"""android_signing.py: the key is made once, kept, never replaced or half made, and nothing secret of it is shown. Every key here is
a text a fake JDK writes into a temp folder; the person's real key folder is never named or read."""

import os
import stat
import subprocess
from pathlib import Path

import pytest

from export_support import tree, write

import android_signing
from package_desktop import PackageError

KEY_BYTES = "private key bytes"
posix_modes = pytest.mark.skipif(os.name == "nt", reason="Windows has no file modes to check")


class FakeJdk:
    """keytool writes a keystore and the Java program the two files; `fail` names the one that fails instead, saying the password."""

    def __init__(self, fail: str = ""):
        self.fail = fail
        self.commands = []
        self.passwords = []

    def __call__(self, command, variables):
        self.commands.append(list(command))
        password = variables[android_signing.PASSWORD_VARIABLE]
        self.passwords.append(password)
        program = Path(command[0]).name
        if program == self.fail:
            return subprocess.CompletedProcess(command, 1, f"cannot do it with {password}\n", "")
        if program == "keytool":
            write(Path(command[command.index("-keystore") + 1]), "keystore")
        else:
            write(Path(command[-2]), KEY_BYTES)
            write(Path(command[-1]), "certificate")
        return subprocess.CompletedProcess(command, 0, "", "")


def make(folder: Path, jdk: FakeJdk, log: list[str] | None = None):
    lines = [] if log is None else log
    return android_signing.signing_key(folder, keytool="keytool", java="java", runner=jdk, log=lines.append)


def test_the_first_call_makes_the_key_and_every_later_one_signs_with_it(tmp_path):
    folder = tmp_path / "data" / "BagiEngine" / "android-signing"
    jdk, log = FakeJdk(), []

    key = make(folder, jdk, log)
    made = tree(folder)
    again = make(folder, jdk, log)

    assert key == again and key.key == folder / "key.pk8" and key.certificate == folder / "cert.pem"
    assert [Path(command[0]).name for command in jdk.commands] == ["keytool", "java"]
    assert tree(folder) == made and set(made) == {"key.pk8", "cert.pem"}
    assert str(folder) in log[0] and "keep a copy of this folder" in log[0]
    assert str(folder) in log[1] and "keep a copy" not in log[1]
    assert os.listdir(folder.parent) == ["android-signing"]


def test_the_key_is_rsa_of_a_long_life_and_its_password_is_on_no_command_line_and_in_no_line(tmp_path):
    jdk, log = FakeJdk(), []

    make(tmp_path / "key", jdk, log)

    keytool, java = jdk.commands
    assert keytool[keytool.index("-keyalg") + 1] == "RSA" and keytool[keytool.index("-keysize") + 1] == "2048"
    assert int(keytool[keytool.index("-validity") + 1]) >= 10000
    assert keytool[keytool.index("-storepass:env") + 1] == android_signing.PASSWORD_VARIABLE
    assert Path(java[1]).is_file()
    password = jdk.passwords[0]
    assert len(password) > 20 and set(jdk.passwords) == {password}
    shown = " ".join([*keytool, *java, *log])
    assert password not in shown and KEY_BYTES not in shown
    # The keystore is gone with its temp folder
    assert not Path(keytool[keytool.index("-keystore") + 1]).exists()


@posix_modes
def test_the_key_is_readable_by_its_owner_alone(tmp_path):
    folder = tmp_path / "key"

    make(folder, FakeJdk())

    assert stat.S_IMODE(folder.stat().st_mode) == 0o700
    assert stat.S_IMODE((folder / "key.pk8").stat().st_mode) == 0o600


def test_an_empty_folder_that_is_there_takes_the_key(tmp_path):
    folder = tmp_path / "key"
    folder.mkdir()

    make(folder, FakeJdk())

    assert set(tree(folder)) == {"key.pk8", "cert.pem"}


@pytest.mark.parametrize("present, missing", [("key.pk8", "cert.pem"), ("cert.pem", "key.pk8")])
def test_half_a_key_is_refused_and_not_made_whole(tmp_path, present, missing):
    folder = tmp_path / "key"
    write(folder / present, "the old one")
    jdk = FakeJdk()

    with pytest.raises(PackageError, match=f"has {present} but no {missing}"):
        make(folder, jdk)

    assert not jdk.commands and tree(folder) == {present: b"the old one"}


def test_a_folder_that_holds_other_things_takes_no_new_key(tmp_path):
    folder = tmp_path / "key"
    write(folder / "notes.txt", "mine")

    with pytest.raises(PackageError, match="empty or not there"):
        make(folder, FakeJdk())

    assert tree(folder) == {"notes.txt": b"mine"} and os.listdir(tmp_path) == ["key"]


@pytest.mark.parametrize("program", ["keytool", "java"])
def test_a_tool_that_fails_leaves_nothing_and_does_not_say_the_password(tmp_path, program):
    folder = tmp_path / "data" / "key"
    jdk, log = FakeJdk(fail=program), []

    with pytest.raises(PackageError, match=f"{program} failed") as failure:
        make(folder, jdk, log)

    assert jdk.passwords[0] not in str(failure.value) and "***" in str(failure.value)
    assert not log and os.listdir(folder.parent) == []


def test_a_key_another_export_made_in_the_meantime_is_kept(tmp_path):
    folder = tmp_path / "key"
    jdk, log = FakeJdk(), []

    def racing(command, variables):
        if Path(command[0]).name == "java":
            write(folder / "key.pk8", "theirs")
            write(folder / "cert.pem", "theirs too")
        return jdk(command, variables)

    android_signing.signing_key(folder, keytool="keytool", java="java", runner=racing, log=log.append)

    assert tree(folder) == {"key.pk8": b"theirs", "cert.pem": b"theirs too"}
    assert "keep a copy" not in log[0]


def test_a_key_folder_in_the_project_is_refused(tmp_path):
    project = tmp_path / "project"
    project.mkdir()

    with pytest.raises(PackageError, match="cannot lie in the project"):
        android_signing.check(project / "keys", project, tmp_path / "out")

    android_signing.check(tmp_path / "keys", project, tmp_path / "out")
    assert not (project / "keys").exists() and not (tmp_path / "keys").exists()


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
