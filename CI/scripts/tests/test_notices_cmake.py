"""cmake/BagiNotices.cmake included alone into a throwaway project: where the notices file lands for a plain executable, an app bundle,
the web and a program that shares its folder, which table of a game is taken, and the NDK's section of an Android build (a fake NDK tree on the
host). Skipped without cmake and a C compiler."""

import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ENGINE_ROOT = Path(__file__).resolve().parents[3]
NOTICES_CMAKE = ENGINE_ROOT / "cmake" / "BagiNotices.cmake"
FILE_NAME = "THIRD_PARTY_NOTICES.txt"
# A component of the engine's table that needs no submodule
COMPONENT = "* EABase (Electronic Arts)"
# One that only a page carries; its licence text is in the tree itself
WEB_COMPONENT = "* Emscripten runtime"
# Left to itself cmake takes Visual Studio on Windows, which puts the program into a folder per configuration: configure as the presets do
GENERATOR = ["-G", "Ninja", f"-DCMAKE_TOOLCHAIN_FILE={(ENGINE_ROOT / 'cmake' / 'toolchains' / 'windows.cmake').as_posix()}"] if sys.platform == "win32" else []

pytestmark = pytest.mark.skipif(
    shutil.which("cmake") is None or not any(shutil.which(cc) for cc in ("cc", "clang", "gcc")) or (bool(GENERATOR) and shutil.which("ninja") is None),
    reason="needs cmake, a C compiler and on Windows ninja")


def run(command: list[str], cwd: Path) -> None:
    result = subprocess.run(command, cwd=cwd, capture_output=True, text=True, check=False)
    assert result.returncode == 0, result.stdout + result.stderr


def make_project(tmp_path: Path, body: str, definitions: list[str], rebuild: bool = False) -> Path:
    source = tmp_path / "src"
    source.mkdir(parents=True)
    (source / "main.c").write_text("int main(void) { return 0; }\n")
    (source / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.31)\nproject(NoticesProbe C)\n"
        "find_package(Python3 COMPONENTS Interpreter REQUIRED)\n"
        f'include("{NOTICES_CMAKE.as_posix()}")\n'
        "set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)\n" + body)
    build = tmp_path / "build"
    run(["cmake", "-S", str(source), "-B", str(build), *GENERATOR, *definitions], tmp_path)
    run(["cmake", "--build", str(build)], tmp_path)
    if rebuild:
        # A changed source relinks, so both POST_BUILD steps run again over the file the first run left
        (source / "main.c").write_text("int main(void) { return 1; }\n")
        run(["cmake", "--build", str(build)], tmp_path)
    return build / "bin"


def test_a_plain_executable_gets_the_file_next_to_it(tmp_path):
    bin_dir = make_project(tmp_path, "add_executable(Plain main.c)\nbe_add_third_party_notices(Plain)\n", [])
    text = (bin_dir / FILE_NAME).read_text()
    assert COMPONENT in text and WEB_COMPONENT not in text


@pytest.mark.skipif(sys.platform != "darwin", reason="an app bundle is a macOS target")
def test_an_app_bundle_gets_the_file_in_its_resources(tmp_path):
    body = ("add_executable(Plain main.c)\nbe_add_third_party_notices(Plain)\n"
            "add_executable(Packed MACOSX_BUNDLE main.c)\nbe_add_third_party_notices(Packed)\n")
    bin_dir = make_project(tmp_path, body, [])
    assert COMPONENT in (bin_dir / "Packed.app" / "Contents" / "Resources" / FILE_NAME).read_text()
    assert COMPONENT in (bin_dir / FILE_NAME).read_text()
    assert not (bin_dir / "Packed.app" / "Contents" / "MacOS" / FILE_NAME).exists()


def test_the_web_gets_the_file_named_after_the_page(tmp_path):
    bin_dir = make_project(tmp_path, "add_executable(Page main.c)\nbe_add_third_party_notices(Page)\n", ["-DENGINE_TARGET_WEB=TRUE"])
    text = (bin_dir / "Page.notices.txt").read_text()
    assert COMPONENT in text and WEB_COMPONENT in text
    assert not (bin_dir / FILE_NAME).exists()


def test_a_program_that_shares_its_folder_gets_a_file_of_its_own(tmp_path):
    (tmp_path / "server.md").write_text(
        "| Path | Component | Version | Licence | Licence file | In a game |\n|---|---|---|---|---|---|\n"
        "| `server.md` | Server part | 1 | CC0 | `server.md` | ships |\n")
    body = ("add_executable(Plain main.c)\nbe_add_third_party_notices(Plain)\n"
            "add_executable(Server main.c)\n"
            f'be_add_third_party_notices(Server PER_TARGET GAME_NOTICES "{(tmp_path / "server.md").as_posix()}")\n')
    bin_dir = make_project(tmp_path, body, [])
    own = (bin_dir / "Server.notices.txt").read_text()
    assert COMPONENT in own and "* Server part" in own
    shared = (bin_dir / FILE_NAME).read_text()
    assert COMPONENT in shared and "* Server part" not in shared


def test_the_game_table_of_a_product(tmp_path):
    game = tmp_path / "game"
    game.mkdir()
    (game / "THIRD_PARTY_NOTICES.md").write_text("the game's\n")
    engine = (ENGINE_ROOT / "THIRD_PARTY_NOTICES.md").as_posix()
    body = (f'be_game_notices_table(FOUND "{game.as_posix()}" "")\n'
            'be_game_notices_table(NAMED "' + game.as_posix() + '" "own.md")\n'
            'be_game_notices_table(NONE "${CMAKE_CURRENT_SOURCE_DIR}" "")\n'
            f'be_game_notices_table(ENGINES "{game.as_posix()}" "{engine}")\n'
            'file(WRITE "${CMAKE_BINARY_DIR}/bin/tables.txt" "${FOUND}\\n${NAMED}\\n${NONE}\\n${ENGINES}\\n")\n')
    found, named, none, engines = (make_project(tmp_path, body, []) / "tables.txt").read_text().split("\n")[:4]
    assert Path(found).samefile(game / "THIRD_PARTY_NOTICES.md")
    assert Path(named).is_absolute() and Path(named).parts[-2:] == ("src", "own.md")
    assert none == "" and engines == ""


def test_a_game_table_is_added_to_the_file(tmp_path):
    (tmp_path / "game").mkdir()
    (tmp_path / "game" / "THIRD_PARTY_NOTICES.md").write_text(
        "| Path | Component | Version | Licence | Licence file | In a game |\n|---|---|---|---|---|---|\n"
        "| `music.ogg` | Game music | 1 | CC0 | `MUSIC-LICENSE.txt` | ships |\n")
    (tmp_path / "game" / "MUSIC-LICENSE.txt").write_text("CC0 text of the game music\n")
    body = f'add_executable(Plain main.c)\nbe_add_third_party_notices(Plain GAME_NOTICES "{(tmp_path / "game" / "THIRD_PARTY_NOTICES.md").as_posix()}")\n'
    text = (make_project(tmp_path, body, []) / FILE_NAME).read_text()
    assert COMPONENT in text and "* Game music" in text and "CC0 text of the game music" in text


NDK_MARKER = "ANDROID NDK LICENCE TEXTS"
LLVM_TEXT = "LLVM runtime text of the fake NDK"
BIONIC_TEXT = "bionic text of the fake NDK"
CPUFEATURES_TEXT = "cpufeatures NOTICE of the fake NDK"


def make_ndk(tmp_path: Path) -> Path:
    ndk = tmp_path / "ndk"
    host = ndk / "toolchains" / "llvm" / "prebuilt" / "host-x86_64"
    (host / "sysroot").mkdir(parents=True)
    (ndk / "sources" / "android" / "cpufeatures").mkdir(parents=True)
    (host / "NOTICE").write_text(LLVM_TEXT + "\n")
    (host / "sysroot" / "NOTICE").write_text(BIONIC_TEXT + "\n")
    (ndk / "sources" / "android" / "cpufeatures" / "NOTICE").write_text(CPUFEATURES_TEXT + "\n")
    (ndk / "sources" / "android" / "cpufeatures" / "cpu-features.c").write_text("/* BSD head of cpu-features.c */\n")
    return ndk


def android_definitions(ndk: Path, build_type: str) -> list[str]:
    return ["-DENGINE_TARGET_ANDROID=ON", f"-DANDROID_NDK_ROOT={ndk.as_posix()}", f"-DCMAKE_BUILD_TYPE={build_type}"]


def test_an_android_build_appends_the_ndks_texts_after_the_bundlers(tmp_path):
    ndk = make_ndk(tmp_path)
    bin_dir = make_project(tmp_path, "add_executable(Plain main.c)\nbe_add_third_party_notices(Plain)\n", android_definitions(ndk, "Release"))
    text = (bin_dir / FILE_NAME).read_text()
    assert text.index(COMPONENT) < text.index(NDK_MARKER)
    assert text.count(NDK_MARKER) == 1
    assert LLVM_TEXT in text and BIONIC_TEXT in text
    assert CPUFEATURES_TEXT not in text


def test_a_debug_android_build_adds_cpufeatures(tmp_path):
    ndk = make_ndk(tmp_path)
    bin_dir = make_project(tmp_path, "add_executable(Plain main.c)\nbe_add_third_party_notices(Plain)\n", android_definitions(ndk, "Debug"))
    text = (bin_dir / FILE_NAME).read_text()
    assert CPUFEATURES_TEXT in text and "BSD head of cpu-features.c" in text


def test_a_rebuild_after_the_bundler_rewrote_the_file_gives_the_same_bytes(tmp_path):
    ndk = make_ndk(tmp_path / "a")
    body = "add_executable(Plain main.c)\nbe_add_third_party_notices(Plain)\n"
    once = make_project(tmp_path / "a", body, android_definitions(ndk, "Release"))
    twice = make_project(tmp_path / "b", body, android_definitions(ndk, "Release"), rebuild=True)
    assert (twice / FILE_NAME).read_bytes() == (once / FILE_NAME).read_bytes()


def test_a_missing_ndk_text_fails_the_build_naming_the_path(tmp_path):
    ndk = make_ndk(tmp_path)
    missing = ndk / "toolchains" / "llvm" / "prebuilt" / "host-x86_64" / "sysroot" / "NOTICE"
    missing.unlink()
    source = tmp_path / "src"
    source.mkdir()
    (source / "main.c").write_text("int main(void) { return 0; }\n")
    (source / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.31)\nproject(NoticesProbe C)\n"
        "find_package(Python3 COMPONENTS Interpreter REQUIRED)\n"
        f'include("{NOTICES_CMAKE.as_posix()}")\n'
        "add_executable(Plain main.c)\nbe_add_third_party_notices(Plain)\n")
    build = tmp_path / "build"
    run(["cmake", "-S", str(source), "-B", str(build), *GENERATOR, *android_definitions(ndk, "Release")], tmp_path)
    result = subprocess.run(["cmake", "--build", str(build)], cwd=tmp_path, capture_output=True, text=True, check=False)
    assert result.returncode != 0
    assert missing.as_posix() in result.stdout + result.stderr


def test_a_host_build_and_a_per_target_program_get_no_ndk_section(tmp_path):
    ndk = make_ndk(tmp_path)
    body = ("add_executable(Plain main.c)\nbe_add_third_party_notices(Plain)\n"
            "add_executable(Server main.c)\nbe_add_third_party_notices(Server PER_TARGET)\n")
    host = make_project(tmp_path / "host", body, [f"-DANDROID_NDK_ROOT={ndk.as_posix()}"])
    assert NDK_MARKER not in (host / FILE_NAME).read_text()
    android = make_project(tmp_path / "android", body, android_definitions(ndk, "Release"))
    assert NDK_MARKER in (android / FILE_NAME).read_text()
    assert NDK_MARKER not in (android / "Server.notices.txt").read_text()
