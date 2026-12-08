"""stress_matrix.py: the cell of a scene on a backend, and the whole script against the fake BagiStress of test_stress_frames.py."""

import json
import os
import subprocess
import sys
from pathlib import Path

PERF_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PERF_DIR))

import stress_frames  # noqa: E402
import stress_matrix  # noqa: E402


def ramp_line(count: int, verified: bool = True, capped: bool = False, aborted: bool = False) -> dict:
    return {"objectsAt60fps": count, "verified": verified, "capped": capped, "aborted": aborted}


def test_a_cell_is_the_median_of_its_runs():
    assert stress_matrix.cell_of([ramp_line(900), ramp_line(100), ramp_line(500)]) == "500"
    assert stress_matrix.cell_of([ramp_line(100), ramp_line(301)]) == "200"


def test_a_doubt_of_any_run_is_marked_in_the_cell():
    assert stress_matrix.cell_of([ramp_line(500), ramp_line(500, verified=False)]) == "500 (unverified)"
    assert stress_matrix.cell_of([ramp_line(4000000, capped=True)]) == "4000000 (capped)"
    assert stress_matrix.cell_of([ramp_line(700, verified=False, aborted=True)]) == "700 (aborted)"


def test_the_repetitions_of_a_cell_are_ramps_by_the_cpu_time(monkeypatch):
    counts = iter([100, 900, 300])
    asked = []

    def run(args):
        asked.append(args)
        return json.dumps(ramp_line(next(counts)))

    monkeypatch.setattr(stress_frames, "run", run)
    assert stress_matrix.measure(Path("BagiStress"), "ui", "vulkan", 3, "8.3") == ("300", None)
    flags = stress_frames.stress_flags(asked[0])
    assert "--stress-ramp" in flags and "--stress-measure=cpu" in flags and "--stress-budget-ms=8.3" in flags


def run_matrix(exe: Path, *extra: str, env: dict | None = None) -> subprocess.CompletedProcess:
    return subprocess.run(
        [sys.executable, str(PERF_DIR / "stress_matrix.py"), "--exe", str(exe), *extra],
        capture_output=True,
        text=True,
        timeout=60,
        env={**os.environ, **(env or {})},
    )


def rows_of(report: str) -> dict[str, list[str]]:
    rows = [[cell.strip() for cell in line.strip("|").split("|")] for line in report.splitlines() if line.startswith("| ")]
    return {row[0]: row[1:] for row in rows}


def test_the_table_has_a_cell_per_scene_and_backend_and_skips_what_cannot_run(fake_stress_exe, tmp_path):
    out = tmp_path / "table.md"
    result = run_matrix(fake_stress_exe, "--scenes", "ui,cubes", "--backends", "software,vulkan,sdl-gpu-api", "--out", str(out), env={"FAKE_STRESS_UNAVAILABLE": "vulkan"})
    assert result.returncode == 0, result.stderr
    assert rows_of(result.stdout) == {
        "scene": ["software", "vulkan", "sdl-gpu-api"],
        "ui": ["1000", "not available", "1000"],
        "cubes": ["no 3D", "not available", "1000"],
    }
    assert "ui on vulkan: Backend 'vulkan' is not available" in result.stdout
    assert "Machine: `" in result.stdout
    assert out.read_text(encoding="utf-8") == result.stdout


def test_a_backend_that_finds_no_3d_is_not_a_failure(fake_stress_exe):
    result = run_matrix(fake_stress_exe, "--scenes", "cubes", "--backends", "vulkan", env={"FAKE_STRESS_MODE": "no3d"})
    assert result.returncode == 0, result.stderr
    assert rows_of(result.stdout)["cubes"] == ["no 3D"]


def test_a_run_that_fails_marks_its_cell_and_the_exit_code(fake_stress_exe):
    result = run_matrix(fake_stress_exe, "--scenes", "ui", "--backends", "software", env={"FAKE_STRESS_MODE": "noline"})
    assert result.returncode == 1
    assert rows_of(result.stdout)["ui"] == ["failed"]
    assert "the run is over" in result.stderr  # the end of the game's log


def test_an_unknown_backend_is_refused(fake_stress_exe):
    result = run_matrix(fake_stress_exe, "--backends", "metal")
    assert result.returncode == 2 and "metal" in result.stderr
