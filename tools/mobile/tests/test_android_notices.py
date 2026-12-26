"""Tests of tools/mobile/android_notices.py on a fake NDK tree and APK-like zips in tmp_path. Run: .venv/bin/python -m pytest tools/mobile/tests"""

import os
import subprocess
import sys
import zipfile
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import android_notices  # noqa: E402

ENGINE_TEXT = "THIRD-PARTY NOTICES\n\n* SDL 3\n    path: external/SDL\n\nLicence file: external/SDL/LICENSE.txt\n\nzlib text\n"
LLVM_TEXT = "LLVM text\nApache 2.0 with LLVM Exceptions\n"
BIONIC_TEXT = "bionic text\nBSD\n"
CPUFEATURES_NOTICE = "cpufeatures NOTICE\nApache 2.0\n"
CPUFEATURES_SOURCE = '/*\n * Copyright (C) 2010 The Android Open Source Project\n * BSD text\n */\n\n#include "cpu-features.h"\n/* not licence */\n'


def write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode("utf-8"))


def make_ndk(root: Path) -> Path:
    ndk = root / "ndk"
    host = ndk / "toolchains/llvm/prebuilt/darwin-x86_64"
    write(host / "NOTICE", LLVM_TEXT)
    write(host / "sysroot/NOTICE", BIONIC_TEXT)
    write(ndk / "sources/android/cpufeatures/NOTICE", CPUFEATURES_NOTICE)
    write(ndk / "sources/android/cpufeatures/cpu-features.c", CPUFEATURES_SOURCE)
    return ndk


def make_apk(path: Path, entries: dict[str, str]) -> Path:
    with zipfile.ZipFile(path, "w") as archive:
        for name, text in entries.items():
            archive.writestr(name, text)
    return path


def run(*argv: str) -> int:
    try:
        return android_notices.main(list(argv))
    except SystemExit as stop:
        return int(stop.code)


class Fixture:
    def __init__(self, root: Path) -> None:
        self.root = root
        self.ndk = make_ndk(root)
        self.host = self.ndk / "toolchains/llvm/prebuilt/darwin-x86_64"
        self.notices = root / "THIRD_PARTY_NOTICES.txt"
        write(self.notices, ENGINE_TEXT)

    def append(self, build_type: str = "Release") -> int:
        return run("append", "--notices", str(self.notices), "--ndk", str(self.ndk), "--build-type", build_type)

    def text(self) -> str:
        return self.notices.read_bytes().decode("utf-8")

    def apk(self, entries: dict[str, str]) -> Path:
        return make_apk(self.root / "game.apk", entries)


@pytest.fixture
def fake(tmp_path: Path) -> Fixture:
    return Fixture(tmp_path)


def test_append_keeps_the_bundlers_text_and_adds_the_section_once(fake: Fixture) -> None:
    assert fake.append() == 0
    text = fake.text()
    assert text.startswith(ENGINE_TEXT + "\n" + android_notices.MARKER + "\n")
    assert text.count(android_notices.MARKER) == 1
    assert LLVM_TEXT in text
    assert BIONIC_TEXT in text


def test_a_second_append_gives_the_same_bytes(fake: Fixture) -> None:
    fake.append()
    first = fake.notices.read_bytes()
    assert fake.append() == 0
    assert fake.notices.read_bytes() == first


def test_an_older_section_is_replaced_not_doubled(fake: Fixture) -> None:
    fake.append()
    write(fake.host / "NOTICE", "LLVM text of a newer NDK\n")
    assert fake.append() == 0
    text = fake.text()
    assert text.count(android_notices.MARKER) == 1
    assert "LLVM text of a newer NDK" in text
    assert LLVM_TEXT not in text
    assert text.startswith(ENGINE_TEXT + "\n" + android_notices.MARKER)


def test_the_bundler_rewriting_the_file_gives_the_bytes_of_the_first_append(fake: Fixture) -> None:
    fake.append()
    first = fake.notices.read_bytes()
    write(fake.notices, ENGINE_TEXT)
    fake.append()
    assert fake.notices.read_bytes() == first


def test_cpufeatures_only_in_a_debug_build(fake: Fixture) -> None:
    fake.append("Release")
    assert "cpufeatures" not in fake.text()
    assert fake.append("Debug") == 0
    text = fake.text()
    assert CPUFEATURES_NOTICE in text
    assert "BSD text" in text
    assert "not licence" not in text
    assert fake.append("Release") == 0
    assert "cpufeatures" not in fake.text()


def test_a_missing_text_fails_and_leaves_the_file_untouched(fake: Fixture, capsys: pytest.CaptureFixture[str]) -> None:
    (fake.host / "sysroot/NOTICE").unlink()
    assert fake.append() == 1
    assert (fake.host / "sysroot/NOTICE").as_posix() in capsys.readouterr().err
    assert fake.text() == ENGINE_TEXT


def test_a_missing_cpufeatures_text_fails_for_debug_only(fake: Fixture) -> None:
    (fake.ndk / "sources/android/cpufeatures/NOTICE").unlink()
    assert fake.append("Release") == 0
    write(fake.notices, ENGINE_TEXT)
    assert fake.append("Debug") == 1
    assert fake.text() == ENGINE_TEXT


def test_two_host_folders_are_not_guessed(fake: Fixture, capsys: pytest.CaptureFixture[str]) -> None:
    (fake.ndk / "toolchains/llvm/prebuilt/linux-x86_64").mkdir()
    assert fake.append() == 1
    assert "more than one host folder" in capsys.readouterr().err
    assert fake.text() == ENGINE_TEXT


def test_no_notices_file_fails(fake: Fixture) -> None:
    fake.notices.unlink()
    assert fake.append() == 1


def test_bad_usage_is_exit_2(fake: Fixture) -> None:
    assert run("append", "--ndk", str(fake.ndk)) == 2
    assert run() == 2


def test_verify_passes_on_an_apk_with_the_section(fake: Fixture, capsys: pytest.CaptureFixture[str]) -> None:
    fake.append()
    assert run("verify", "--apk", str(fake.apk({android_notices.APK_ENTRY: fake.text()}))) == 0
    assert capsys.readouterr().err == ""


def test_verify_fails_without_the_section(fake: Fixture, capsys: pytest.CaptureFixture[str]) -> None:
    assert run("verify", "--apk", str(fake.apk({android_notices.APK_ENTRY: ENGINE_TEXT}))) == 1
    assert android_notices.MARKER in capsys.readouterr().err


def test_verify_fails_without_the_entry(fake: Fixture, capsys: pytest.CaptureFixture[str]) -> None:
    assert run("verify", "--apk", str(fake.apk({"assets/other.txt": "x"}))) == 1
    assert android_notices.APK_ENTRY in capsys.readouterr().err


def test_verify_fails_on_an_empty_body(fake: Fixture, capsys: pytest.CaptureFixture[str]) -> None:
    write(fake.host / "NOTICE", "\n")
    fake.append()
    assert run("verify", "--apk", str(fake.apk({android_notices.APK_ENTRY: fake.text()}))) == 1
    err = capsys.readouterr().err
    assert android_notices.LLVM_TITLE in err
    assert android_notices.BIONIC_TITLE not in err


def test_verify_fails_when_a_required_text_is_missing(fake: Fixture, capsys: pytest.CaptureFixture[str]) -> None:
    fake.append()
    text = fake.text().replace(android_notices.TITLE_PREFIX + android_notices.BIONIC_TITLE, "Licence text: renamed")
    assert run("verify", "--apk", str(fake.apk({android_notices.APK_ENTRY: text}))) == 1
    assert android_notices.BIONIC_TITLE in capsys.readouterr().err


def test_verify_on_a_file_that_is_not_a_zip_fails(tmp_path: Path) -> None:
    path = tmp_path / "bad.apk"
    path.write_bytes(b"not a zip")
    assert run("verify", "--apk", str(path)) == 1


def newest_installed_ndk() -> Path | None:
    for name in ("ANDROID_NDK_ROOT", "ANDROID_NDK_HOME"):
        if os.environ.get(name) and Path(os.environ[name]).is_dir():
            return Path(os.environ[name])
    for name in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        if os.environ.get(name):
            versions = sorted(path for path in (Path(os.environ[name]) / "ndk").glob("*") if path.is_dir())
            if versions:
                return versions[-1]
    versions = sorted(path for path in (Path.home() / "Library/Android/sdk/ndk").glob("*") if path.is_dir())
    return versions[-1] if versions else None


@pytest.mark.skipif(newest_installed_ndk() is None, reason="no Android NDK on this machine")
def test_the_real_ndk_has_every_text_a_debug_build_appends(tmp_path: Path) -> None:
    notices = tmp_path / "THIRD_PARTY_NOTICES.txt"
    write(notices, ENGINE_TEXT)
    script = Path(android_notices.__file__)
    done = subprocess.run(
        [sys.executable, str(script), "append", "--notices", str(notices), "--ndk", str(newest_installed_ndk()), "--build-type", "Debug"],
        capture_output=True,
        text=True,
    )
    assert done.returncode == 0, done.stderr
    apk = make_apk(tmp_path / "real.apk", {android_notices.APK_ENTRY: notices.read_text(encoding="utf-8")})
    assert android_notices.verify(apk) == []
    assert notices.read_text(encoding="utf-8").count(android_notices.TITLE_PREFIX) == 4
