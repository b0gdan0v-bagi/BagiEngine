"""`be_app_changelog_version` of `cmake/BagiAppChangelog.cmake`, run by `cmake -P`."""

import shutil
import subprocess
from pathlib import Path

import pytest
from conftest import ENGINE_ROOT, changelog

pytestmark = pytest.mark.skipif(shutil.which("cmake") is None, reason="no cmake")


def read_by_cmake(tmp_path: Path, version: bytes | None) -> subprocess.CompletedProcess:
    if version is not None:
        path = tmp_path / changelog.APP_VERSION_FILE
        path.parent.mkdir()
        path.write_bytes(version)
    script = tmp_path / "read.cmake"
    module = (ENGINE_ROOT / "cmake" / "BagiAppChangelog.cmake").as_posix()
    script.write_text(f'include("{module}")\nbe_app_changelog_version("{tmp_path.as_posix()}" VERSION)\nmessage(STATUS "version=[${{VERSION}}]")\n', encoding="utf-8")
    return subprocess.run(["cmake", "-P", str(script)], capture_output=True, text=True, encoding="utf-8", timeout=60)


@pytest.mark.parametrize(("version", "read"), [(None, ""), (b"0.3.0\n", "0.3.0"), (b"1.12.4\r\n", "1.12.4")])
def test_the_version_of_the_file(tmp_path, version, read):
    result = read_by_cmake(tmp_path, version)
    assert result.returncode == 0, result.stderr
    assert f"version=[{read}]" in result.stdout


def test_a_malformed_file_stops_the_configure(tmp_path):
    result = read_by_cmake(tmp_path, b"0.3\n")
    assert result.returncode != 0
    assert "version.txt" in result.stderr
