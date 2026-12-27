"""stress_post.py: the table over a fake `stress_frames.run()` (the lines of the real game are checked by hand; the scripts around it by test_stress_frames.py)."""

import io
import json
import sys
from pathlib import Path

import pytest

PERF_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PERF_DIR))

import stress_frames  # noqa: E402
import stress_post  # noqa: E402

BASE_FRAME_MS = 2.0
STEP_COST_MS = {"tonemap": 0.5, "bloom": 1.0, "fxaa": 0.25, "lut": 0.25, "vignette": 0.0, "dof": 1.5, "taa": 0.75, "motionblur": 1.25, "ssr": 1.75, "all": 2.0, "depth": 0.1, "normals": 0.4}
AO_COST_MS = {"low": 0.2, "medium": 0.4, "high": 0.8}


def line_of(flags: list[str], round_bias: float = 0.0, gpu: float = 1.0) -> dict:
    """What a fake game prints: the frame time grows with the steps of `--stress-post` and the quality of `--stress-ao`, plus `round_bias` for the
    drift of the machine."""
    post = next((flag.split("=", 1)[1] for flag in flags if flag.startswith("--stress-post=")), "")
    cost = sum(STEP_COST_MS[step] for step in post.split(",")) if post else 0.0
    cost += sum(AO_COST_MS[flag.split("=", 1)[1]] for flag in flags if flag.startswith("--stress-ao="))
    frame = BASE_FRAME_MS + cost + round_bias
    return {"frameMsP50": frame, "cpuMsP50": frame - 0.1, "gpuMsP50": gpu, "outputWidth": 1920, "outputHeight": 1080}


def fake_run(monkeypatch, make_line=None, fail_when=None):
    """Replaces stress_frames.run(); returns the list of the argparse namespaces it was asked to run."""
    asked = []

    def run(args):
        asked.append(args)
        if fail_when is not None:
            fail_when(args, len(asked))
        return json.dumps((make_line or line_of)(stress_frames.stress_flags(args)))

    monkeypatch.setattr(stress_frames, "run", run)
    return asked


def run_script(monkeypatch, capsys, tmp_path, *argv: str):
    exe = tmp_path / "BagiStress"
    exe.write_text("")
    monkeypatch.setattr(sys, "argv", ["stress_post.py", "--exe", str(exe), *argv])
    code = stress_post.main()
    captured = capsys.readouterr()
    return code, captured.out, captured.err


def rows_of(report: str, backend: str) -> dict[str, list[str]]:
    section = report.split(f"### {backend}")[1].split("###")[0]
    rows = [[cell.strip() for cell in line.strip("|").split("|")] for line in section.splitlines() if line.startswith("| ")]
    return {row[0]: row[1:] for row in rows if row[0] != "row"}


def test_the_deltas_are_against_the_row_without_the_flag(monkeypatch, capsys, tmp_path):
    fake_run(monkeypatch)
    code, out, _ = run_script(monkeypatch, capsys, tmp_path, "--backends", "vulkan", "--repetitions", "1")
    assert code == 0
    rows = rows_of(out, "vulkan")
    assert rows["none"] == ["2.00", "1.90", "1.00", "+0.00", "+0.00", "+0.00"]
    assert rows["tonemap+bloom"][0] == "3.50" and rows["tonemap+bloom"][3] == "+1.50"
    assert rows["all"][3] == "+2.00"
    assert rows["tonemap+dof"][3] == "+2.00"
    assert rows["tonemap+taa"][3] == "+1.25"
    assert rows["tonemap+motionblur"][3] == "+1.75"
    assert rows["tonemap+depth"][3] == "+0.60" and rows["tonemap+normals"][3] == "+0.90"
    assert rows["tonemap+ao-low"][3] == "+0.70" and rows["tonemap+ao-medium"][3] == "+0.90" and rows["tonemap+ao-high"][3] == "+1.30"
    assert "Output 1920 x 1080, count 200" in out and "Machine: `" in out


def test_the_rows_are_run_interleaved_and_a_cell_is_the_median_of_the_rounds(monkeypatch, capsys, tmp_path):
    biases = iter([0.0, 0.0, 10.0, 10.0, 0.0, 0.0])  # round 2 hit by a slow moment: the median of three rounds ignores it
    asked = fake_run(monkeypatch, make_line=lambda flags: line_of(flags, round_bias=next(biases)))
    monkeypatch.setattr(stress_post, "ROWS", (("none", None, None), ("tonemap", "tonemap", None)))
    code, out, _ = run_script(monkeypatch, capsys, tmp_path, "--backends", "vulkan", "--repetitions", "3")
    assert code == 0
    posts = [next((flag for flag in stress_frames.stress_flags(args) if flag.startswith("--stress-post")), "-") for args in asked]
    assert posts == ["-", "--stress-post=tonemap"] * 3
    rows = rows_of(out, "vulkan")
    assert rows["none"][0] == "2.00" and rows["tonemap"][0] == "2.50"


def test_the_gpu_time_is_shown_only_when_every_run_has_one(monkeypatch, capsys, tmp_path):
    gpus = iter([1.0, 1.0, 1.0, 0.0])  # in the order of the runs: the second run of `tonemap` has a stale timestamp (0)
    fake_run(monkeypatch, make_line=lambda flags: line_of(flags, gpu=next(gpus)))
    monkeypatch.setattr(stress_post, "ROWS", (("none", None, None), ("tonemap", "tonemap", None)))
    _, out, _ = run_script(monkeypatch, capsys, tmp_path, "--backends", "vulkan", "--repetitions", "2")
    rows = rows_of(out, "vulkan")
    assert rows["none"][2] == "1.00" and rows["tonemap"][2] == "-" and rows["tonemap"][5] == "-"


def test_a_backend_the_machine_lacks_is_not_a_failure(monkeypatch, capsys, tmp_path):
    def unavailable(args, _count):
        if args.backend == "vulkan":
            raise stress_frames.BackendUnavailable("Backend 'vulkan' is not available")

    fake_run(monkeypatch, fail_when=unavailable)
    code, out, _ = run_script(monkeypatch, capsys, tmp_path, "--repetitions", "1")
    assert code == 0
    assert "not available: Backend 'vulkan' is not available" in out.split("### vulkan")[1].split("###")[0]
    assert rows_of(out, "sdl-gpu-api")["none"][0] == "2.00"


def test_a_failed_run_marks_its_row_and_the_exit_code(monkeypatch, capsys, tmp_path):
    def crash(args, _count):
        if "--stress-post=tonemap,bloom" in stress_frames.stress_flags(args):
            raise stress_frames.StressRunError("the game ended with exit code 4\n--- game log (tail) ---")

    fake_run(monkeypatch, fail_when=crash)
    code, out, err = run_script(monkeypatch, capsys, tmp_path, "--backends", "vulkan", "--repetitions", "2")
    assert code == 1
    rows = rows_of(out, "vulkan")
    assert rows["tonemap+bloom"][:3] == ["failed"] * 3 and rows["tonemap"][0] == "2.50"
    assert "tonemap+bloom: the game ended with exit code 4" in err


def test_a_stdout_without_the_delta_sign_still_gets_the_table_and_out_holds_it(monkeypatch, tmp_path):
    fake_run(monkeypatch)
    stdout = io.TextIOWrapper(io.BytesIO(), encoding="cp1251")
    exe, out = tmp_path / "BagiStress", tmp_path / "table.md"
    exe.write_text("")
    monkeypatch.setattr(sys, "argv", ["stress_post.py", "--exe", str(exe), "--backends", "vulkan", "--repetitions", "1", "--out", str(out)])
    monkeypatch.setattr(sys, "stdout", stdout)
    assert stress_post.main() == 0
    stdout.flush()
    assert "Δ frame" in out.read_text(encoding="utf-8")
    assert "\\u0394 frame" in stdout.buffer.getvalue().decode("cp1251")


def test_an_out_that_cannot_be_written_still_prints_the_table(monkeypatch, capsys, tmp_path):
    fake_run(monkeypatch)
    with pytest.raises(OSError):
        run_script(monkeypatch, capsys, tmp_path, "--backends", "vulkan", "--repetitions", "1", "--out", str(tmp_path / "missing" / "table.md"))
    assert "| row | frame ms |" in capsys.readouterr().out


def test_the_runs_are_the_small_fixed_runs_of_a_3d_scene(monkeypatch, capsys, tmp_path):
    asked = fake_run(monkeypatch)
    run_script(monkeypatch, capsys, tmp_path, "--scene", "crowd", "--backends", "sdl-gpu-api", "--repetitions", "1", "--count", "50", "--frames", "40", "--warmup", "5")
    flags = stress_frames.stress_flags(asked[0])
    assert {"--stress-scene=crowd", "--stress-count=50", "--stress-frames=40", "--stress-warmup=5"} <= set(flags)
    assert asked[0].backend == "sdl-gpu-api" and len(asked) == len(stress_post.ROWS)


@pytest.mark.parametrize("backend", ["software", "sdl-gpu", "metal"])
def test_a_backend_without_3d_is_refused(backend, tmp_path, capsys):
    exe = tmp_path / "BagiStress"
    exe.write_text("")
    with pytest.raises(SystemExit):
        stress_post.parse_args(["--exe", str(exe), "--backends", backend])
    assert backend in capsys.readouterr().err
