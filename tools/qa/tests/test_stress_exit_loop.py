"""The pure parts of tools/stress/qa/exit_loop.py: how a run is judged and what is started. No app is started here."""

import importlib.util
from pathlib import Path

import pytest

SCRIPT = Path(__file__).resolve().parents[2] / "stress" / "qa" / "exit_loop.py"
STARTED = "[Info] [12:00:00.000] VulkanRendererBackend: Initialized successfully"
RESULT = '{"backend":"vulkan","frames":20,"workMs":0.2}'


@pytest.fixture(scope="module")
def loop():
    spec = importlib.util.spec_from_file_location("exit_loop", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def test_a_run_that_started_the_backend_and_reported_is_ok(loop):
    assert loop.verdict(0, f"{STARTED}\n{RESULT}\n", "vulkan") == loop.OK


@pytest.mark.parametrize("output", ["", STARTED, RESULT, f"{STARTED}\n{{not json\n", f'{STARTED}\n{{"event":"log"}}\n'])
def test_exit_0_without_the_start_line_and_the_result_is_no_pass(loop, output):
    assert loop.verdict(0, output, "vulkan") == loop.NOT_PROVEN


def test_the_start_line_of_the_other_backend_proves_nothing(loop):
    assert loop.verdict(0, f"{STARTED}\n{RESULT}\n", "sdl-gpu-api") == loop.NOT_PROVEN


@pytest.mark.parametrize("code", [0xC0000005, 0xC0000409, -11])
def test_a_status_code_or_a_signal_is_a_crash_whatever_was_printed(loop, code):
    assert loop.verdict(code, f"{STARTED}\n{RESULT}\n", "vulkan") == loop.CRASH


def test_another_code_is_a_failure_and_a_run_ended_by_the_limit_a_hang(loop):
    assert loop.verdict(1, f"{STARTED}\n{RESULT}\n", "vulkan") == loop.FAILED
    assert loop.verdict(0xFFFFFFFF, STARTED, "vulkan") == loop.FAILED  # the app's `return -1` on Windows
    assert loop.verdict(None, STARTED, "vulkan") == loop.HANG


def test_a_run_is_a_hidden_window_that_ends_by_itself(loop):
    command = loop.run_command(Path("/app/BagiStress"), "vulkan", ["--editor"])
    assert command[0] == str(Path("/app/BagiStress"))
    assert {"--control", "--control-port=0", "--hidden-window", "--backend=vulkan"} <= set(command)
    assert "--headless" not in command and "--manual-clock" not in command
    assert any(argument.startswith("--stress-frames=") for argument in command)
    assert command[-1] == "--editor"


def test_the_gpu_load_has_no_frame_count_to_end_it(loop):
    command = loop.run_command(Path("/app/BagiStress"), "sdl-gpu-api", app=loop.LOAD_ARGUMENTS)
    assert not any(argument.startswith("--stress-frames=") for argument in command)


def test_the_arguments_after_the_separator_are_the_apps(loop):
    args = loop.parse_arguments(["--exe", "BagiStress", "--backend", "vulkan", "--runs", "3", "--env", "A=b=c", "--", "--editor", "--runs=1"])
    assert args.extra == ["--editor", "--runs=1"]
    assert args.runs == 3
    assert args.env == [("A", "b=c")]


def test_an_output_folder_inside_a_work_tree_is_refused(loop, tmp_path):
    (tmp_path / ".git").mkdir()
    with pytest.raises(SystemExit):
        loop.parse_arguments(["--exe", "BagiStress", "--backend", "vulkan", "--runs", "1", "--out", str(tmp_path / "out")])


def test_without_the_executable_the_series_is_skipped(loop, tmp_path):
    assert loop.main(["--exe", str(tmp_path / "none"), "--backend", "vulkan", "--runs", "1"]) == loop.EXIT_SKIPPED
