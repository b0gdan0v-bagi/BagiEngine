"""The Android presets and the NDK search of cmake/android/BagiAndroidToolchain.cmake, without an NDK.
Run: .venv/bin/python -m pytest tools/mobile/tests"""

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ENGINE = Path(__file__).resolve().parents[3]
TOOLCHAIN = ENGINE / "cmake" / "android" / "BagiAndroidToolchain.cmake"
# Left to itself cmake takes Visual Studio on Windows, where file(GENERATE) cannot write one file of $<TARGET_FILE:...> for every configuration
GENERATOR = ["-G", "Ninja", f"-DCMAKE_TOOLCHAIN_FILE={(ENGINE / 'cmake' / 'toolchains' / 'windows.cmake').as_posix()}"] if sys.platform == "win32" else []


def presets():
    return json.loads((ENGINE / "CMakePresets.json").read_text(encoding="utf-8"))


def by_name(items):
    return {item["name"]: item for item in items}


def test_android_presets_build_for_arm64_with_the_engine_toolchain_and_have_no_tests():
    data = presets()
    configure = by_name(data["configurePresets"])
    base = configure["android"]
    assert base["toolchainFile"] == "${fileDir}/cmake/android/BagiAndroidToolchain.cmake"
    assert base["cacheVariables"]["ANDROID_ABI"] == "arm64-v8a"
    assert base["cacheVariables"]["ENGINE_BUILD_TESTS"] == "OFF"
    assert "condition" not in base
    for name in ("android-debug", "android-release", "android-release-stats"):
        assert "android" in configure[name]["inherits"]
        assert by_name(data["buildPresets"])[name]["configurePreset"] == name
        assert name not in by_name(data["testPresets"])


def test_the_editor_preset_is_a_release_build_whose_editor_wins_over_the_android_base():
    data = presets()
    inherits = by_name(data["configurePresets"])["android-editor"]["inherits"]
    # The first preset of `inherits` wins a conflict, and `android` sets BE_WITH_EDITOR=OFF
    assert inherits.index("editor") < inherits.index("android")
    assert "release" in inherits
    assert by_name(data["buildPresets"])["android-editor"]["configurePreset"] == "android-editor"
    assert "android-editor" not in by_name(data["testPresets"])


def fake_ndk(root: Path, version: str) -> Path:
    ndk = root / "ndk" / version
    toolchain = ndk / "build" / "cmake" / "android.toolchain.cmake"
    toolchain.parent.mkdir(parents=True)
    toolchain.write_text(f'message(STATUS "fake NDK {version}")\n', encoding="utf-8")
    return ndk


def run_toolchain(environment: dict) -> subprocess.CompletedProcess:
    env = {key: value for key, value in os.environ.items() if not key.startswith("ANDROID_")}
    env.update(environment)
    return subprocess.run(["cmake", "-P", str(TOOLCHAIN)], capture_output=True, text=True, env=env, check=False)


needs_cmake = pytest.mark.skipif(shutil.which("cmake") is None, reason="no cmake")
needs_c_project = pytest.mark.skipif(
    shutil.which("cmake") is None or not any(shutil.which(cc) for cc in ("cc", "clang", "gcc")) or (bool(GENERATOR) and shutil.which("ninja") is None),
    reason="needs cmake, a C compiler and on Windows ninja")


@needs_cmake
def test_the_newest_ndk_of_the_sdk_is_taken(tmp_path):
    for version in ("27.2.12479018", "30.0.16248370", "29.0.14206865"):
        fake_ndk(tmp_path, version)

    result = run_toolchain({"ANDROID_HOME": str(tmp_path), "HOME": str(tmp_path / "home")})

    assert result.returncode == 0, result.stderr
    assert "fake NDK 30.0.16248370" in result.stdout + result.stderr


@needs_cmake
def test_ndk_root_wins_over_the_sdk(tmp_path):
    fake_ndk(tmp_path / "sdk", "30.0.16248370")
    chosen = fake_ndk(tmp_path / "other", "26.1.10909125")

    result = run_toolchain({"ANDROID_HOME": str(tmp_path / "sdk"), "ANDROID_NDK_ROOT": str(chosen), "HOME": str(tmp_path / "home")})

    assert result.returncode == 0, result.stderr
    assert "fake NDK 26.1.10909125" in result.stdout + result.stderr


@needs_cmake
def test_no_ndk_is_a_configure_error_that_says_how_to_install_one(tmp_path):
    result = run_toolchain({"ANDROID_HOME": str(tmp_path), "HOME": str(tmp_path / "home"), "LOCALAPPDATA": str(tmp_path)})

    assert result.returncode != 0
    assert "sdkmanager" in result.stderr


def configure_description(tmp_path: Path, *arguments: str) -> dict:
    """Configures a project whose one target goes through be_android_configure_target and reads the <Name>.json it generates."""
    source = tmp_path / "source"
    source.mkdir(parents=True)
    (source / "probe.c").write_text("int probe(void) { return 0; }\n", encoding="utf-8")
    (source / "CMakeLists.txt").write_text(
        'cmake_minimum_required(VERSION 3.31)\nproject(Probe LANGUAGES C)\n'
        f'include("{(ENGINE / "cmake" / "BagiAndroid.cmake").as_posix()}")\n'
        'set(ANDROID_ABI arm64-v8a)\nset(ANDROID_PLATFORM_LEVEL 26)\nset(BAGI_ENGINE_DIR /engine)\n'
        'add_library(Game SHARED probe.c)\n'
        'be_android_configure_target(Game APP_ROOT /game NOTICES_FILE /notices.txt)\n', encoding="utf-8")
    result = subprocess.run(["cmake", "-S", str(source), "-B", str(tmp_path / "build"), *GENERATOR, *arguments], capture_output=True, text=True, check=False)
    assert result.returncode == 0, result.stderr
    return json.loads((tmp_path / "build" / "android" / "Game.json").read_text(encoding="utf-8"))


@needs_c_project
def test_the_build_description_names_the_cooked_shaders_of_the_cache_variable(tmp_path):
    assert configure_description(tmp_path / "none")["shaderDir"] == ""
    assert configure_description(tmp_path / "set", "-DENGINE_ANDROID_SHADER_DIR=/cook/Game")["shaderDir"] == "/cook/Game"


@needs_c_project
def test_the_build_description_says_whether_the_app_has_the_editor(tmp_path):
    assert configure_description(tmp_path / "plain")["editor"] is False
    assert configure_description(tmp_path / "editor", "-DBE_EDITOR_ENABLED=TRUE")["editor"] is True
