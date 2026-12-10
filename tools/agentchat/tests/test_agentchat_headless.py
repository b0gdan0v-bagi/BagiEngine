"""The agent chat end to end in a headless editor (tools/agentchat/headless_check.py), against the Debug BagiStress.

Both backends: the scripted fake, and the real ClaudeCodeBackend over the fake `claude` and the real tool server. The check also plays the restart rule, reads
`editor_selection` and takes the Viewport's picture. Skipped when that build is missing, has no editor
or (claude_code) there is no `mcp`.
"""

import importlib.util
import sys
from pathlib import Path

import pytest

AGENTCHAT_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(AGENTCHAT_DIR.parent / "control"))

from game_process import preset_executable  # noqa: E402

DEBUG_PRESETS = ("macos-debug", "windows-msvc-debug", "windows-clang-debug", "debug")

# Loaded by path: tools/artgen has a module of the same name, and a run of both suites in one process must keep them apart
_spec = importlib.util.spec_from_file_location("agentchat_headless_check", AGENTCHAT_DIR / "headless_check.py")
headless_check = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(headless_check)


def debug_stress_executable() -> Path | None:
    candidates = (preset_executable(preset, "BagiStress") for preset in DEBUG_PRESETS)
    return next((path for path in candidates if path.is_file()), None)


@pytest.mark.parametrize("backend", headless_check.BACKENDS)
def test_a_message_is_answered_through_the_bridge_without_a_frame(backend, capsys):
    exe = debug_stress_executable()
    if exe is None:
        pytest.skip("no Debug BagiStress build")
    code = headless_check.main(["--exe", str(exe), "--backend", backend])
    output = capsys.readouterr().out
    if code == headless_check.EXIT_SKIPPED:
        pytest.skip("this build has no editor")
    assert code == headless_check.EXIT_PASSED, output
