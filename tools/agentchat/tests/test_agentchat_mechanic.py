"""The mechanic check (tools/agentchat/mechanic_check.py) with the fake `claude`, against the Debug BagiDemo: the bridge, the tool server and the script tools
carry both reference solutions to a scene that behaves as asked, and the guide's blocks compile. Skipped when that build is missing, has no editor or there is no `mcp`.
"""

import pytest

import mechanic_check
from game_process import preset_executable

DEBUG_PRESETS = ("macos-debug", "windows-msvc-debug", "windows-clang-debug", "debug")


def test_the_reference_scripts_make_both_mechanics_work(capsys):
    candidates = (preset_executable(preset, "BagiDemo") for preset in DEBUG_PRESETS)
    exe = next((path for path in candidates if path.is_file()), None)
    if exe is None:
        pytest.skip("no Debug BagiDemo build")
    code = mechanic_check.main(["--exe", str(exe)])
    output = capsys.readouterr().out
    if code == mechanic_check.headless.EXIT_SKIPPED:
        pytest.skip(output.strip().splitlines()[-1])
    assert code == mechanic_check.headless.EXIT_PASSED, output
