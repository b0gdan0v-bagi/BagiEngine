"""headless_frames.py: the summary of the `frame_stats` frames (the whole script needs a game)."""

import sys
from pathlib import Path

import pytest

PERF_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PERF_DIR))

import headless_frames  # noqa: E402


def make_frame(primitives: int, gpu_ms: float | None) -> dict:
    return {
        "cpuMs": 1.0,
        "drawCalls": 1,
        "primitives": primitives,
        "triangles": 2 * primitives,
        "textureSwitches": 0,
        "batchBreaks": {"Texture": 2 * primitives, "Boundary": 1},
        "geometryUploadBytes": 10 * primitives,
        "textureUploadBytes": 0,
        "allocCount": 0,
        "allocBytes": 0,
        "gpuMs": gpu_ms,
        "stagesMs": {"Present": 0.5},
    }


def test_work_ms_leaves_out_the_present_and_the_wait() -> None:
    frame = {**make_frame(1, 0.0), "cpuMs": 10.0, "stagesMs": {"Update": 2.0, "Present": 3.0, "Wait": 4.0}}
    assert headless_frames.summarize_frames([frame])["workMs"] == pytest.approx(3.0)


def test_the_gpu_time_is_the_mean_of_the_frames_that_have_one() -> None:
    result = headless_frames.summarize_frames([make_frame(10, 0.0), make_frame(20, 4.0), make_frame(30, 8.0)])
    assert result["gpuMs"] == 6.0
    assert result["primitives"] == 20


def test_the_batch_breaks_and_the_uploads_are_means() -> None:
    result = headless_frames.summarize_frames([make_frame(10, 0.0), make_frame(20, 0.0)])
    assert (result["batchBreakTexture"], result["batchBreakBoundary"]) == (30, 1)
    assert (result["geometryUploadBytes"], result["textureUploadBytes"]) == (150, 0)


def test_a_gpu_backend_runs_in_a_hidden_window() -> None:
    exe = Path("game")
    assert {"--headless", "--draw-steps"} <= set(headless_frames.app_command(exe, 1, "software", ()))
    command = headless_frames.app_command(exe, 1, "vulkan", ("--x",))
    assert "--headless" not in command and "--draw-steps" not in command
    assert {"--hidden-window", "--backend=vulkan", "--x", "--manual-clock"} <= set(command)


def test_no_frame_with_a_gpu_time_reports_zero() -> None:
    assert headless_frames.summarize_frames([make_frame(1, 0.0)])["gpuMs"] == 0.0


def test_a_renderer_that_cannot_time_the_gpu_gives_null_and_reports_zero() -> None:
    assert headless_frames.summarize_frames([make_frame(1, None), make_frame(2, None)])["gpuMs"] == 0.0
