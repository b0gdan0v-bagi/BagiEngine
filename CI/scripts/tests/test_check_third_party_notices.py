"""check_third_party_notices.py on small trees made in a temp folder."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import check_third_party_notices as notices  # noqa: E402
import setup_emsdk  # noqa: E402

HEADER = "| Path | Component | Version | Licence | Licence file | In a game |\n|---|---|---|---|---|---|\n"


def make_tree(root: Path, rows: str) -> None:
    (root / "external" / "SDL").mkdir(parents=True)
    (root / "external" / "SDL" / "LICENSE.txt").write_text("zlib")
    (root / "src" / "Modules" / "BECore").mkdir(parents=True)
    (root / "src" / "Modules" / "BECore" / "CLAUDE.md").write_text("own")
    (root / "src" / "Modules" / "fmt").mkdir(parents=True)
    (root / "src" / "Modules" / "fmt" / "LICENSE").write_text("MIT")
    (root / "src" / "Modules" / "fmt" / "format.h").write_text("// fmt")
    (root / "assets" / "fonts").mkdir(parents=True)
    (root / "assets" / "fonts" / "A.ttf").write_bytes(b"\0")
    (root / "assets" / "fonts" / "A-OFL.txt").write_text("OFL")
    (root / notices.NOTICES).write_text(HEADER + rows)


FULL = (
    "| `external/SDL` | SDL | 3 | zlib | `external/SDL/LICENSE.txt` | ships |\n"
    "| `src/Modules/fmt` | fmt | 11 | MIT | `src/Modules/fmt/LICENSE` | ships |\n"
    "| `assets/fonts/A.ttf` | A | 1 | OFL | `assets/fonts/A-OFL.txt` | ships |\n"
)


def test_a_tree_with_every_row_passes(tmp_path):
    make_tree(tmp_path, FULL)
    assert notices.check(tmp_path) == []


def test_a_new_external_folder_without_a_row_is_named(tmp_path):
    make_tree(tmp_path, FULL)
    (tmp_path / "external" / "zlib").mkdir()
    assert notices.check(tmp_path) == ["external/zlib: no row in THIRD_PARTY_NOTICES.md"]


def test_a_module_without_its_own_claude_md_is_third_party(tmp_path):
    make_tree(tmp_path, FULL)
    (tmp_path / "src" / "Modules" / "glm").mkdir()
    assert notices.check(tmp_path) == ["src/Modules/glm: no row in THIRD_PARTY_NOTICES.md"]


def test_a_font_and_a_vendored_source_file_need_rows(tmp_path):
    make_tree(tmp_path, FULL)
    (tmp_path / "assets" / "fonts" / "B.otf").write_bytes(b"\0")
    (tmp_path / "src" / "Widgets").mkdir(parents=True)
    (tmp_path / "src" / "Widgets" / "Icons.h").write_text("// from upstream\n// Vendored: do not edit by hand.\n")
    assert notices.check(tmp_path) == ["assets/fonts/B.otf: no row in THIRD_PARTY_NOTICES.md", "src/Widgets/Icons.h: no row in THIRD_PARTY_NOTICES.md"]


def test_a_row_whose_path_or_licence_file_is_gone_is_named(tmp_path):
    make_tree(tmp_path, FULL + "| `external/gone` | Gone | 1 | MIT | `external/gone/LICENSE` | ships |\n")
    (tmp_path / "src" / "Modules" / "fmt" / "LICENSE").unlink()
    assert notices.check(tmp_path) == [
        "src/Modules/fmt: the licence file src/Modules/fmt/LICENSE does not exist",
        "external/gone: the row's path does not exist",
        "external/gone: the licence file external/gone/LICENSE does not exist",
    ]


def test_a_row_without_a_licence_file_is_allowed(tmp_path):
    make_tree(tmp_path, FULL + "| `src/Modules/BECore` | own | - | - | none: see notes | - |\n")
    assert notices.check(tmp_path) == []


def test_a_row_inside_a_submodule_that_is_not_checked_out_is_left_alone(tmp_path):
    make_tree(tmp_path, FULL + "| `external/emsdk` | emsdk | 4 | MIT | `external/emsdk/LICENSE` | build only |\n"
              "| `external/SDL/external/libwebp` | libwebp | 1 | BSD | `external/SDL/external/libwebp/COPYING` | ships |\n")
    (tmp_path / "external" / "emsdk").mkdir()
    (tmp_path / "external" / "SDL" / "external" / "libwebp").mkdir(parents=True)
    assert notices.check(tmp_path) == []


SDK_ROWS = (
    "| `external/emsdk` | Runtime | emsdk {version} | MIT | `web/licenses/Emscripten-LICENSE.txt` | ships on the web |\n"
    "| `external/emsdk` | dlmalloc | 2.8.6 (emsdk {version}) | CC0 | `web/licenses/dlmalloc-LICENSE.txt` | ships on the web |\n"
)
SDK_SOURCES = Path("external") / "emsdk" / setup_emsdk.VERSION_FILE.parent


def make_web_tree(root: Path, row_version: str = setup_emsdk.EMSDK_VERSION) -> None:
    """A tree with two copies of SDK licences and external/emsdk as a worker folder has it: empty."""
    make_tree(root, FULL + SDK_ROWS.format(version=row_version))
    (root / "web" / "licenses").mkdir(parents=True)
    (root / "web" / "licenses" / "Emscripten-LICENSE.txt").write_bytes(b"MIT\nor NCSA\n")
    (root / "web" / "licenses" / "dlmalloc-LICENSE.txt").write_bytes(b"public domain\n")
    (root / "external" / "emsdk").mkdir()


def install_sdk(root: Path, version: str, licence: bytes) -> None:
    (root / SDK_SOURCES).mkdir(parents=True)
    (root / "external" / "emsdk" / setup_emsdk.VERSION_FILE).write_text(f'"{version}"\n')
    (root / SDK_SOURCES / "LICENSE").write_bytes(licence)


def test_the_copies_of_the_sdk_licences_pass_without_an_installed_sdk(tmp_path):
    make_web_tree(tmp_path)
    assert notices.check(tmp_path) == []


def test_a_row_of_a_copy_that_names_another_sdk_version_is_named(tmp_path):
    make_web_tree(tmp_path, setup_emsdk.EMSDK_VERSION + "0")
    expected = "external/emsdk: the row of web/licenses/{} does not say emsdk " + setup_emsdk.EMSDK_VERSION
    assert notices.check(tmp_path) == [expected.format("Emscripten-LICENSE.txt"), expected.format("dlmalloc-LICENSE.txt")]


@pytest.mark.parametrize("source", [b"MIT\nor NCSA\n", b"MIT\r\nor NCSA\r\n"])
def test_a_copy_that_reads_as_its_source_in_the_installed_sdk_passes(tmp_path, source):
    make_web_tree(tmp_path)
    install_sdk(tmp_path, setup_emsdk.EMSDK_VERSION, source)
    assert notices.check(tmp_path) == []


def test_a_copy_that_differs_from_the_installed_sdk_is_named(tmp_path):
    make_web_tree(tmp_path)
    install_sdk(tmp_path, setup_emsdk.EMSDK_VERSION, b"MIT\nonly\n")
    assert notices.check(tmp_path) == ["web/licenses/Emscripten-LICENSE.txt: differs from external/emsdk/upstream/emscripten/LICENSE "
                                       "of the installed SDK, copy it again"]


def test_an_installed_sdk_of_another_version_is_not_compared(tmp_path):
    make_web_tree(tmp_path)
    install_sdk(tmp_path, "1.0.0", b"another text\n")
    assert notices.check(tmp_path) == []


def test_a_deleted_copy_is_named_while_the_sdk_submodule_is_not_checked_out(tmp_path):
    make_web_tree(tmp_path)
    (tmp_path / "web" / "licenses" / "dlmalloc-LICENSE.txt").unlink()
    assert notices.check(tmp_path) == ["external/emsdk: the licence file web/licenses/dlmalloc-LICENSE.txt does not exist"]
