"""The test run a build leaves behind it: a process that outlives the command that started it, on every system."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import publish_gate  # noqa: E402


class Started:
    pid = 4242


def test_the_background_run_is_spawned_detached(tmp_path, monkeypatch):
    options = {"a_marker_of": "bagi_process.detached_options"}
    monkeypatch.setattr(publish_gate.bagi_process, "detached_options", lambda: options)
    monkeypatch.setattr(publish_gate, "current_branch", lambda root, environ: "main")
    monkeypatch.setattr(publish_gate.alltests_results, "git", lambda root, *args: "0" * 40)
    monkeypatch.setattr(publish_gate.alltests_results, "default_work_dir", lambda root: tmp_path / "work")
    monkeypatch.setattr(publish_gate, "alltests_command", lambda *args: ["alltests", "--repo", str(tmp_path)])
    spawned = []

    def spawn(command, **kwargs):
        spawned.append(kwargs)
        return Started()

    line = publish_gate.start_background_tests(tmp_path, "engine", environ={}, recorded=lambda root, commit: None,
                                               running=lambda work: "", spawn=spawn)
    assert "in the background (pid 4242" in line
    [kwargs] = spawned
    assert kwargs["a_marker_of"] == options["a_marker_of"]
