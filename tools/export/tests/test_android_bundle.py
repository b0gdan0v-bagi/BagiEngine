"""The content bundle of an APK made of a ready player, as write_bundle of tools/mobile/android_apk.py writes it. The editor lists and
stamps the same files in C++ (ExportAndroid of src/Widgets/Export/), and android_bundle_cases.json holds both."""

import json
from pathlib import Path

import pytest

from export_support import write

import android_project  # first: it puts tools/mobile on the path
import android_apk

CASES = json.loads(Path(__file__).with_name("android_bundle_cases.json").read_text(encoding="utf-8"))


@pytest.mark.parametrize("case", CASES, ids=[case["name"] for case in CASES])
def test_the_bundle_of_a_ready_player_is_the_editors(tmp_path, case):
    player, project = tmp_path / "player", tmp_path / "project"
    for folder, files in ((player, case["player"]), (project, case["project"])):
        for name, text in files.items():
            write(folder / name, text)
    cooked = tmp_path / "cooked"
    cooked.mkdir()
    # The project has no shaders of its own, so the engine's are the player's
    shaders = android_project.compose_shaders(project, cooked, tmp_path / "checkout", tmp_path / "shaders", player / "shaders")
    build = android_apk.AppBuild(target=case["target"], abi="arm64-v8a", min_sdk=26, build_type="Release",
                                 engine_root=player / "engine", app_root=project, notices=tmp_path / "notices", libraries=(),
                                 shader_dir=shaders)

    android_apk.write_bundle(build, tmp_path / "bundle")

    assert (tmp_path / "bundle" / android_apk.INDEX_FILE).read_text(encoding="utf-8").splitlines() == case["index"]
