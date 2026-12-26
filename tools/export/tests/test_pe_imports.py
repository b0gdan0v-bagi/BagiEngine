"""The reader of a PE file's imports, on small files built here and on a DLL of the SDL_image submodule."""

from pathlib import Path

import pytest

from export_support import PE_OFFSET, SECTION_OFFSET, pe_file

import pe_imports
from package_desktop import PackageError

WEBP = Path(__file__).resolve().parents[3] / "external" / "SDL_image" / "VisualC" / "external" / "optional" / "x64" / "libwebp-7.dll"

def read(tmp_path: Path, data: bytes) -> list[str]:
    file = tmp_path / "program.exe"
    file.write_bytes(data)
    return pe_imports.imported_libraries(file)


@pytest.mark.parametrize("bits", [32, 64])
def test_the_names_of_both_tables_are_read(tmp_path, bits):
    data = pe_file(["KERNEL32.dll", "vulkan-1.dll"], ["dbghelp.dll"], bits=bits)

    assert read(tmp_path, data) == ["KERNEL32.dll", "vulkan-1.dll", "dbghelp.dll"]


def test_a_file_that_imports_nothing_says_so(tmp_path):
    assert read(tmp_path, pe_file()) == []


@pytest.mark.parametrize("data", [
    b"",
    b"\x7fELF" + bytes(200),
    b"MZ" + bytes(200),
    pe_file(["KERNEL32.dll"])[:PE_OFFSET + 30],
    pe_file(["KERNEL32.dll"])[:SECTION_OFFSET],
    pe_file(["KERNEL32.dll"])[:-1],
    pe_file(delayed=["dbghelp.dll"], delay_attributes=0),
], ids=["empty", "another format", "DOS only", "cut header", "no section", "cut name", "delay by address"])
def test_a_file_that_cannot_be_read_is_an_error_and_no_empty_list(tmp_path, data):
    with pytest.raises(PackageError, match="program.exe"):
        read(tmp_path, data)


@pytest.mark.skipif(not WEBP.is_file(), reason="the SDL_image submodule is not there")
def test_a_dll_a_linker_made_is_read():
    names = [name.lower() for name in pe_imports.imported_libraries(WEBP)]

    assert "kernel32.dll" in names
    assert all(name.endswith(".dll") for name in names)
