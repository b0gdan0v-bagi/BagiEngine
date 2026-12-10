"""The benchmark `web-size` of the repository's own set (.claude/rules/perf-project.md): its entry as written, and whole runs of its real command
over fake files in a folder of a preset of this test's own."""

import json
import subprocess
import sys
from pathlib import Path

import pytest

PERF_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PERF_DIR))

import perf  # noqa: E402
import perf_stats  # noqa: E402

RULES = PERF_DIR.parents[1] / perf.RULES_FILE
FAKE_PRESET = "fake-web"
WASM_HEADER = b"\x00asm\x01\x00\x00\x00"


def real_entry() -> dict:
    return next(bench for bench in perf.load_set(RULES)["benchmarks"] if bench["name"] == "web-size")


def test_the_web_size_entry_is_in_its_own_group_with_its_own_build_and_three_size_metrics():
    entry = real_entry()
    assert entry["group"] == "web" and entry["preset"] == "web-release" and entry["targets"] == ["BagiStress"]
    assert entry["requires"] and "--check" in entry["requires"]
    metrics = entry["metrics"]
    assert {name: spec["key"] for name, spec in metrics.items()} == {"wasm_bytes": "wasmBytes", "data_bytes": "dataBytes", "total_bytes": "totalBytes"}
    assert metrics["wasm_bytes"]["thresholdPercent"] == 1 and metrics["data_bytes"]["thresholdPercent"] == 1
    assert metrics["total_bytes"]["gate"] is False and "thresholdPercent" not in metrics["total_bytes"]


class WebSizeRun:
    """The real entry with its preset and `requires` changed, run with `--no-build` in `folder` over files of known sizes."""

    def __init__(self, folder: Path, requires: list[str]):
        self.folder = folder
        self.bin = folder / "build" / FAKE_PRESET / "bin"
        entry = {**real_entry(), "preset": FAKE_PRESET, "requires": requires}
        self.rules = folder / "perf-project.md"
        self.rules.write_text(f"## Benchmark set\n\n```json\n{json.dumps({'area': 'test', 'preset': 'none', 'benchmarks': [entry]})}\n```\n", encoding="utf-8")

    def write(self, wasm_size: int | None, data_size: int | None) -> None:
        self.bin.mkdir(parents=True, exist_ok=True)
        if wasm_size is not None:
            (self.bin / "BagiStress.wasm").write_bytes(WASM_HEADER + b"\x00" * (wasm_size - len(WASM_HEADER)))
        if data_size is not None:
            (self.bin / "BagiStress.data").write_bytes(b"d" * data_size)

    def run(self, *extra: str) -> tuple[subprocess.CompletedProcess, dict]:
        report = self.folder / "report.json"
        done = subprocess.run([sys.executable, str(PERF_DIR / "perf.py"), "--rules", str(self.rules), "--only", "web-size", "--no-build",
                               "--baseline-file", str(self.folder / "baseline.md"), "--json", str(report), *extra],
                              cwd=self.folder, capture_output=True, text=True)
        return done, json.loads(report.read_text(encoding="utf-8")) if report.is_file() else {}


PASSING = ["{python}", "-c", "pass"]


def test_a_plain_run_never_selects_the_web_group_but_the_group_and_all_do(tmp_path):
    run = WebSizeRun(tmp_path, PASSING)
    run.write(wasm_size=5000, data_size=10)
    plain_bench = {"name": "frames", "warmup": 0, "command": ["{python}", "-c", "print('{\"ms\": 1}')"], "metrics": {"ms": {"source": "json", "key": "ms"}}}
    bench_set = {"area": "test", "preset": "none", "repetitions": 1, "benchmarks": [plain_bench, {**real_entry(), "preset": FAKE_PRESET, "requires": PASSING}]}
    run.rules.write_text(f"## Benchmark set\n\n```json\n{json.dumps(bench_set)}\n```\n", encoding="utf-8")
    base = [sys.executable, str(PERF_DIR / "perf.py"), "--rules", str(run.rules), "--no-build", "--baseline-file", str(tmp_path / "baseline.md")]

    def ran(*extra: str) -> subprocess.CompletedProcess:
        return subprocess.run([*base, *extra], cwd=tmp_path, capture_output=True, text=True)

    plain = ran()
    assert plain.returncode == 0 and "frames" in plain.stdout and "web-size" not in plain.stdout, plain.stderr
    for extra, names in ((("--group", "web"), ("web-size",)), (("--group", "all"), ("frames", "web-size"))):
        done = ran(*extra)
        assert done.returncode == 0 and all(name in done.stdout for name in names), done.stderr


def means(report: dict) -> dict:
    return {name: summary["mean"] for name, summary in report["results"]["web-size"]["metrics"].items()}


def test_a_run_reports_the_exact_sizes_of_the_two_files_and_their_sum(tmp_path):
    run = WebSizeRun(tmp_path, PASSING)
    run.write(wasm_size=5000, data_size=1234)
    done, report = run.run()
    assert done.returncode == 0, done.stderr
    assert means(report) == {"wasm_bytes": 5000, "data_bytes": 1234, "total_bytes": 6234}


def test_a_growth_over_one_percent_of_a_part_is_a_regression_and_a_smaller_one_noise(tmp_path):
    run = WebSizeRun(tmp_path, PASSING)
    run.write(wasm_size=100_000, data_size=50_000)
    done, _ = run.run("--update-baseline", "--allow-dirty")
    assert done.returncode == 0, done.stderr

    run.write(wasm_size=100_500, data_size=50_000)
    done, report = run.run()
    assert done.returncode == 0, done.stderr
    assert report["report"]["web-size"]["metrics"]["wasm_bytes"]["verdict"] == perf_stats.NOISE

    run.write(wasm_size=102_000, data_size=50_000)
    done, report = run.run()
    metrics = report["report"]["web-size"]["metrics"]
    assert done.returncode == perf.EXIT_REGRESSION, done.stderr
    assert metrics["wasm_bytes"]["verdict"] == perf_stats.REGRESSION and metrics["data_bytes"]["verdict"] == perf_stats.NOISE
    assert metrics["total_bytes"]["verdict"] != perf_stats.REGRESSION  # informs only


def test_no_build_yet_is_a_skip_and_not_a_failure(tmp_path):
    done, report = WebSizeRun(tmp_path, PASSING).run()
    assert done.returncode == 0, done.stderr
    assert report["results"] == {} and list(report["skipped"]) == ["web-size"]
    assert "build the preset first" in report["skipped"]["web-size"]
    run = WebSizeRun(tmp_path, PASSING)
    run.write(wasm_size=5000, data_size=None)  # a link writes both files: one missing is no build
    assert "web-size" in run.run()[1]["skipped"]


def test_a_failing_requires_skips_the_size_before_any_file_is_looked_at(tmp_path):
    run = WebSizeRun(tmp_path, ["{python}", "-c", "import sys; print('no SDK'); sys.exit(1)"])
    run.write(wasm_size=5000, data_size=10)
    done, report = run.run()
    assert done.returncode == 0, done.stderr
    assert report["skipped"] == {"web-size": "no SDK"} and report["results"] == {}


def test_a_file_that_is_no_wasm_is_a_failure_and_not_a_skip(tmp_path):
    run = WebSizeRun(tmp_path, PASSING)
    run.write(wasm_size=100, data_size=10)
    (run.bin / "BagiStress.wasm").write_bytes(b"half written")
    done, report = run.run()
    assert done.returncode != 0 and report.get("skipped", {}) == {}
