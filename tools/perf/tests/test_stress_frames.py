"""stress_frames.py: the pure parts (the flags, the choice of the line, the step bound) and the whole script against a fake BagiStress
(`fake_stress_game.py`: it quits in the middle of a step and prints its line, as the real game does; the real one is checked by hand and by
the benchmarks of the set)."""

import argparse
import json
import subprocess
import sys
from pathlib import Path

import pytest

PERF_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PERF_DIR))

import stress_frames  # noqa: E402


def make_args(*argv: str) -> argparse.Namespace:
    return stress_frames.parse_args(["--exe", "BagiStress", *argv])


def test_a_fixed_run_passes_the_count_the_frames_and_the_warmup():
    flags = stress_frames.stress_flags(make_args("--scene=ui", "--count=300", "--frames=600", "--warmup=30"))
    assert flags == ["--stress-scene=ui", "--stress-measure=work", "--stress-atlases=4", "--stress-count=300", "--stress-frames=600", "--stress-warmup=30"]


def test_a_ramp_passes_neither_the_count_nor_the_frames():
    flags = stress_frames.stress_flags(make_args("--ramp", "--measure=cpu", "--interleave", "--count=7"))
    assert "--stress-ramp" in flags and "--stress-interleave" in flags and "--stress-measure=cpu" in flags
    assert not any(flag.startswith(("--stress-count", "--stress-frames", "--stress-warmup")) for flag in flags)


def test_no_batching_is_a_flag_of_the_game():
    assert "--stress-no-batching" in stress_frames.stress_flags(make_args("--no-batching"))
    assert "--stress-no-batching" not in stress_frames.stress_flags(make_args())


def test_the_budget_of_a_ramp_is_passed_only_when_asked_for():
    assert "--stress-budget-ms=8.3" in stress_frames.stress_flags(make_args("--ramp", "--budget-ms=8.3"))
    assert not any(flag.startswith("--stress-budget-ms") for flag in stress_frames.stress_flags(make_args("--ramp")))


def test_a_load_of_the_sprites_scene_is_passed_only_when_asked_for():
    assert "--stress-sprite-size=256" in stress_frames.stress_flags(make_args("--sprite-size=256"))
    assert "--stress-world=4" in stress_frames.stress_flags(make_args("--world=4"))
    assert "--stress-churn=100" in stress_frames.stress_flags(make_args("--churn=100"))
    assert "--stress-mix" in stress_frames.stress_flags(make_args("--mix"))
    assert "--stress-decals=64" in stress_frames.stress_flags(make_args("--decals=64"))
    assert not any(flag.startswith(("--stress-sprite-size", "--stress-world", "--stress-churn", "--stress-mix")) for flag in stress_frames.stress_flags(make_args()))


def test_the_mode_and_the_threads_of_the_physics_scene_are_passed_only_when_asked_for():
    flags = stress_frames.stress_flags(make_args("--scene=physics", "--physics-mode=settled", "--physics-threads=1"))
    assert "--stress-scene=physics" in flags and "--stress-physics-mode=settled" in flags and "--stress-physics-threads=1" in flags
    assert not any(flag.startswith("--stress-physics") for flag in stress_frames.stress_flags(make_args("--scene=physics")))


def test_the_shape_and_the_floor_of_the_physics3d_scene_are_passed_only_when_asked_for():
    flags = stress_frames.stress_flags(make_args("--scene=physics3d", "--physics-shape=hull", "--physics-floor=mesh"))
    assert {"--stress-scene=physics3d", "--stress-physics-shape=hull", "--stress-physics-floor=mesh"} <= set(flags)
    assert not any(flag.startswith("--stress-physics") for flag in stress_frames.stress_flags(make_args("--scene=physics3d")))


def test_the_physics3d_scene_needs_no_gpu_backend():
    assert stress_frames.parse_args(["--exe", "BagiStress", "--scene", "physics3d"]).backend == stress_frames.DEFAULT_BACKEND


@pytest.mark.parametrize("scene", ["cubes", "crowd", "vegetation", "terrain"])
def test_a_3d_scene_runs_on_a_backend_with_3d_and_the_shadow_can_be_left_out(scene):
    for backend in stress_frames.BACKENDS_3D:
        flags = stress_frames.stress_flags(make_args(f"--scene={scene}", f"--backend={backend}", "--no-shadow"))
        assert f"--stress-scene={scene}" in flags and "--stress-no-shadow" in flags
    assert "--stress-no-shadow" not in stress_frames.stress_flags(make_args(f"--scene={scene}", "--backend=vulkan"))


def test_the_layers_of_the_terrain_scene_are_passed_only_when_asked_for():
    asked = stress_frames.stress_flags(make_args("--scene=terrain", "--backend=vulkan", "--terrain-layers=detiled"))
    assert "--stress-terrain-layers=detiled" in asked
    assert not any(flag.startswith("--stress-terrain") for flag in stress_frames.stress_flags(make_args("--scene=terrain", "--backend=vulkan")))


def test_culling_is_turned_off_only_when_asked_for():
    assert "--stress-no-culling" in stress_frames.stress_flags(make_args("--scene=cubes", "--backend=vulkan", "--no-culling"))
    assert "--stress-no-culling" not in stress_frames.stress_flags(make_args("--scene=cubes", "--backend=vulkan"))


def test_the_levels_of_detail_of_the_crowd_are_asked_for():
    assert "--stress-lod" in stress_frames.stress_flags(make_args("--scene=crowd", "--backend=vulkan", "--lod"))
    assert "--stress-lod" not in stress_frames.stress_flags(make_args("--scene=crowd", "--backend=vulkan"))


def test_the_ride_is_refused_on_the_manual_clock_and_every_other_scene_keeps_it(capsys):
    with pytest.raises(SystemExit):
        make_args("--scene=ride", "--backend=vulkan")
    assert "--real-clock" in capsys.readouterr().err
    ride = stress_frames.app_command(Path("BagiStress"), 7000, make_args("--scene=ride", "--backend=vulkan", "--real-clock"))
    assert "--manual-clock" not in ride and "--stress-scene=ride" in ride and "--hidden-window" in ride
    assert "--manual-clock" in stress_frames.app_command(Path("BagiStress"), 7000, make_args("--scene=terrain", "--backend=vulkan"))


@pytest.mark.parametrize("scene", ["cubes", "crowd", "vegetation", "terrain", "ride"])
@pytest.mark.parametrize("backend", ["software", "sdl-gpu"])
def test_a_3d_scene_is_refused_on_a_backend_without_3d(scene, backend, capsys):
    with pytest.raises(SystemExit):
        make_args(f"--scene={scene}", f"--backend={backend}")
    assert f"--backend {backend} has none" in capsys.readouterr().err


def test_the_software_backend_is_the_headless_run_and_a_gpu_backend_a_hidden_window():
    exe = Path("BagiStress")
    software = stress_frames.app_command(exe, 7000, make_args())
    assert "--headless" in software and "--hidden-window" not in software and not any(arg.startswith("--backend") for arg in software)
    assert "--draw-steps" in software, "a headless run draws no stepped frame by itself, and the frame is what is measured"
    for backend in ("sdl-gpu", "sdl-gpu-api", "vulkan"):
        command = stress_frames.app_command(exe, 7000, make_args(f"--backend={backend}"))
        assert "--hidden-window" in command and f"--backend={backend}" in command and "--headless" not in command
        assert "--control" in command and "--manual-clock" in command and "--draw-steps" not in command


def test_a_trace_is_an_absolute_flag_of_the_game(tmp_path):
    flags = stress_frames.stress_flags(make_args(f"--trace={tmp_path / 'trace.json'}"))
    assert f"--trace={(tmp_path / 'trace.json').resolve()}" in flags


def test_the_step_bound_has_slack_over_the_run_of_the_game():
    assert stress_frames.step_bound(make_args("--frames=600", "--warmup=30")) == 630 + stress_frames.STEP_SLACK_FRAMES
    assert stress_frames.step_bound(make_args("--ramp")) == stress_frames.MAX_RAMP_FRAMES + stress_frames.STEP_SLACK_FRAMES


def test_the_step_bound_of_the_physics_scene_allows_for_the_waits_until_it_is_ready():
    cap = stress_frames.PHYSICS_READY_FRAMES
    for scene in ("physics", "physics3d"):
        assert stress_frames.step_bound(make_args(f"--scene={scene}", "--frames=600", "--warmup=30")) == 630 + cap + stress_frames.STEP_SLACK_FRAMES
    steps = stress_frames.MAX_RAMP_FRAMES // stress_frames.RAMP_STEP_FRAMES
    assert stress_frames.step_bound(make_args("--scene=physics3d", "--ramp")) == stress_frames.MAX_RAMP_FRAMES + steps * cap + stress_frames.STEP_SLACK_FRAMES


def test_the_last_line_that_starts_with_a_brace_is_the_line():
    log = '[Info] [12:00:00.000] start\n{"first": 1}\n[Info] [12:00:00.001] between\n{"second": 2}\n[Info] [12:00:00.002] after\n'
    assert stress_frames.last_json_line(log) == '{"second": 2}'


def test_a_log_without_a_brace_line_has_none():
    assert stress_frames.last_json_line("[Info] [12:00:00.000] start\n  {indented}\n") is None
    assert stress_frames.last_json_line("") is None


def run_script(exe: Path, *extra: str, env: dict | None = None) -> subprocess.CompletedProcess:
    import os

    return subprocess.run(
        [sys.executable, str(PERF_DIR / "stress_frames.py"), "--exe", str(exe), *extra],
        capture_output=True,
        text=True,
        timeout=60,
        env={**os.environ, **(env or {})},
    )


def test_a_fixed_run_prints_the_games_line_and_nothing_else(fake_stress_exe):
    result = run_script(fake_stress_exe, "--scene", "entities", "--count", "50", "--frames", "100", "--warmup", "20", "--chunk", "30")
    assert result.returncode == 0, result.stderr
    assert result.stdout.count("\n") == 1
    line = json.loads(result.stdout)
    assert line["mode"] == "fixed"
    assert "--stress-scene=entities" in line["flags"] and "--stress-count=50" in line["flags"] and "--stress-frames=100" in line["flags"]


def test_the_physics_arguments_reach_the_game(fake_stress_exe):
    result = run_script(fake_stress_exe, "--scene", "physics", "--physics-mode", "settled", "--physics-threads", "1", "--churn", "5", "--frames", "50", "--warmup", "0")
    assert result.returncode == 0, result.stderr
    flags = json.loads(result.stdout)["flags"]
    assert {"--stress-scene=physics", "--stress-physics-mode=settled", "--stress-physics-threads=1", "--stress-churn=5"} <= set(flags)


def test_the_physics3d_arguments_reach_the_game(fake_stress_exe):
    result = run_script(fake_stress_exe, "--scene", "physics3d", "--physics-shape", "mixed", "--physics-floor", "mesh", "--frames", "50", "--warmup", "0")
    assert result.returncode == 0, result.stderr
    flags = json.loads(result.stdout)["flags"]
    assert {"--stress-scene=physics3d", "--stress-physics-shape=mixed", "--stress-physics-floor=mesh"} <= set(flags)


def test_a_ramp_prints_the_ramp_line(fake_stress_exe):
    result = run_script(fake_stress_exe, "--scene", "ui", "--ramp", "--measure", "cpu")
    assert result.returncode == 0, result.stderr
    line = json.loads(result.stdout)
    assert line["mode"] == "ramp" and "--stress-ramp" in line["flags"] and "--stress-measure=cpu" in line["flags"]


def test_a_game_that_quits_without_a_line_is_an_error_with_its_log(fake_stress_exe):
    result = run_script(fake_stress_exe, "--frames", "50", "--warmup", "0", env={"FAKE_STRESS_MODE": "noline"})
    assert result.returncode == 1 and result.stdout == ""
    assert "without a JSON line" in result.stderr and "the run is over" in result.stderr


def test_a_game_without_3d_is_an_error_with_its_words(fake_stress_exe):
    result = run_script(fake_stress_exe, "--scene", "cubes", "--backend", "vulkan", "--frames", "50", "--warmup", "0", env={"FAKE_STRESS_MODE": "no3d"})
    assert result.returncode == 1 and result.stdout == ""
    assert stress_frames.NO_3D_MARKER in result.stderr and "game log (tail)" not in result.stderr


def test_a_non_zero_exit_code_is_an_error_even_with_a_line(fake_stress_exe):
    result = run_script(fake_stress_exe, "--frames", "50", "--warmup", "0", env={"FAKE_STRESS_MODE": "crash"})
    assert result.returncode == 1 and result.stdout == ""
    assert "exit code 4" in result.stderr


def test_a_line_that_is_not_json_is_an_error(fake_stress_exe):
    result = run_script(fake_stress_exe, "--frames", "50", "--warmup", "0", env={"FAKE_STRESS_MODE": "torn"})
    assert result.returncode == 1 and result.stdout == "" and "does not parse" in result.stderr


def test_a_game_that_never_quits_ends_at_the_step_bound(fake_stress_exe):
    result = run_script(fake_stress_exe, "--frames", "10", "--warmup", "0", "--chunk", "400", env={"FAKE_STRESS_MODE": "never"})
    assert result.returncode == 1 and result.stdout == ""
    assert "did not quit in 800 stepped frames" in result.stderr


def test_a_run_on_the_real_clock_waits_for_the_line_and_the_end(fake_stress_exe):
    result = run_script(fake_stress_exe, "--scene", "ride", "--backend", "vulkan", "--real-clock", "--frames", "50")
    assert result.returncode == 0, result.stderr
    flags = json.loads(result.stdout)["flags"]
    assert "--stress-scene=ride" in flags and "--manual-clock" not in flags


def test_a_run_on_the_real_clock_that_never_quits_ends_at_the_time_limit(fake_stress_exe):
    result = run_script(fake_stress_exe, "--real-clock", "--timeout", "1", env={"FAKE_STRESS_MODE": "never"})
    assert result.returncode == 1 and result.stdout == ""
    assert "did not quit in 1 s" in result.stderr


def test_a_missing_backend_is_a_skip_on_the_real_clock_too(fake_stress_exe):
    result = run_script(fake_stress_exe, "--real-clock", "--backend", "vulkan", env={"FAKE_STRESS_MODE": "unavailable"})
    assert result.returncode == stress_frames.EXIT_SKIPPED
    assert result.stdout.startswith("skip: Backend 'vulkan' is not available")


def test_a_crash_on_the_real_clock_is_an_error_even_with_a_line(fake_stress_exe):
    result = run_script(fake_stress_exe, "--real-clock", env={"FAKE_STRESS_MODE": "crash"})
    assert result.returncode == 1 and result.stdout == ""
    assert "exit code 4" in result.stderr


def test_a_gpu_backend_is_passed_to_the_game(fake_stress_exe):
    result = run_script(fake_stress_exe, "--frames", "50", "--warmup", "0", "--backend", "sdl-gpu", "--no-batching")
    assert result.returncode == 0, result.stderr
    flags = json.loads(result.stdout)["flags"]
    assert "--backend=sdl-gpu" in flags and "--hidden-window" in flags and "--stress-no-batching" in flags and "--headless" not in flags


def test_a_missing_backend_is_a_skip_with_the_games_words(fake_stress_exe):
    result = run_script(fake_stress_exe, "--frames", "50", "--warmup", "0", "--backend", "vulkan", env={"FAKE_STRESS_MODE": "unavailable"})
    assert result.returncode == stress_frames.EXIT_SKIPPED
    assert result.stdout == "skip: Backend 'vulkan' is not available on this machine: no Vulkan loader\n"


def test_another_early_exit_stays_an_error(fake_stress_exe):
    result = run_script(fake_stress_exe, "--frames", "50", "--warmup", "0", "--backend", "vulkan", env={"FAKE_STRESS_MODE": "earlyexit"})
    assert result.returncode == 1 and result.stdout == ""
    assert "something else broke" in result.stderr


def test_the_post_steps_are_passed_only_when_asked_for():
    assert "--stress-post=tonemap,bloom" in stress_frames.stress_flags(make_args("--scene=cubes", "--backend=vulkan", "--post=tonemap,bloom"))
    assert "--stress-post=all" in stress_frames.stress_flags(make_args("--scene=crowd", "--backend=sdl-gpu-api", "--post", "all"))
    assert "--stress-post=tonemap,normals" in stress_frames.stress_flags(make_args("--scene=crowd", "--backend=vulkan", "--post=tonemap,normals"))
    assert "--stress-post=depth" in stress_frames.stress_flags(make_args("--scene=cubes", "--backend=vulkan", "--post=depth"))
    assert "--stress-post=tonemap,dof" in stress_frames.stress_flags(make_args("--scene=cubes", "--backend=vulkan", "--post=tonemap,dof"))
    assert "--stress-post=tonemap,taa" in stress_frames.stress_flags(make_args("--scene=cubes", "--backend=vulkan", "--post=tonemap,taa"))
    assert "--stress-post=tonemap,motionblur" in stress_frames.stress_flags(make_args("--scene=cubes", "--backend=vulkan", "--post=tonemap,motionblur"))
    assert "--stress-post=motion" in stress_frames.stress_flags(make_args("--scene=cubes", "--backend=vulkan", "--post=motion"))
    assert not any(flag.startswith("--stress-post") for flag in stress_frames.stress_flags(make_args("--scene=cubes", "--backend=vulkan")))


def test_the_occlusion_is_passed_only_when_asked_for():
    assert "--stress-ao=medium" in stress_frames.stress_flags(make_args("--scene=cubes", "--backend=vulkan", "--ao=medium"))
    assert not any(flag.startswith("--stress-ao") for flag in stress_frames.stress_flags(make_args("--scene=cubes", "--backend=vulkan")))


def test_an_unknown_occlusion_quality_is_refused(capsys):
    with pytest.raises(SystemExit):
        make_args("--scene=cubes", "--backend=vulkan", "--ao=ultra")
    assert "--ao" in capsys.readouterr().err


@pytest.mark.parametrize("value", ["", "tonemap,", "glow", "tonemap,glow"])
def test_a_post_list_with_an_unknown_name_is_refused(value, capsys):
    with pytest.raises(SystemExit):
        make_args("--scene=cubes", "--backend=vulkan", f"--post={value}")
    assert "--post" in capsys.readouterr().err
