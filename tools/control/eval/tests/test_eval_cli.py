"""The command line of the eval over the fake editor and the fake agent: no model, no real editor, no store."""

import io
import json
import shlex
import sys
from dataclasses import replace
from pathlib import Path

import pytest

import eval_baseline
import eval_report
import eval_scenarios
import mcp_eval
import perf_baseline
from fake_executable import run_script, write_executable

HERE = Path(__file__).resolve().parent
SCENARIO = {
    "id": "add-a-node", "group": "scenes-ui", "title": "Add a node", "prompt": "add a node",
    "checks": [{"method": "scene_tree", "expect": {"pointers": {"/nodes/1/name": "Added"}}}],
    "solution": [{"method": "scene_add_node", "params": {"name": "Added"}}],
    "budget": {"calls": 4}, "timeoutSeconds": 30,
}
VACUOUS = {**SCENARIO, "id": "already-true", "checks": [{"method": "scene_tree", "expect": {"pointers": {"/nodes/0/name": "Root"}}}]}
AGENT_COMMAND = f"{shlex.quote(Path(sys.executable).as_posix())} {shlex.quote((HERE / 'fake_agent.py').as_posix())} {{mcp_config}} {{prompt}} 1"


class Terminal(io.StringIO):
    def isatty(self) -> bool:
        return True


@pytest.fixture(autouse=True)
def fixed_commit(monkeypatch):
    monkeypatch.setattr(eval_baseline, "commit_name", lambda root: "abc123")


@pytest.fixture
def editor(tmp_path):
    return write_executable(tmp_path / "bin" / "FakeEditor", run_script(HERE / "fake_editor.py"))


@pytest.fixture
def folder(tmp_path):
    return write_scenarios(tmp_path / "scenarios", SCENARIO)


def write_scenarios(folder: Path, *items: dict) -> Path:
    folder.mkdir(exist_ok=True)
    (folder / "scenes-ui.jsonl").write_text("\n".join(json.dumps(item) for item in items) + "\n", encoding="utf-8")
    return folder


def cli(tmp_path, editor, folder, *extra: str) -> int:
    return mcp_eval.main(["--exe", str(editor), "--scenarios", str(folder), "--scratch", str(tmp_path / "scratch"), "--agent-command", AGENT_COMMAND, *extra])


def test_a_whole_run_twice_the_second_compares_with_the_baseline_the_first_wrote(tmp_path, editor, folder, capsys, monkeypatch):
    baseline = tmp_path / "baseline.md"
    assert cli(tmp_path, editor, folder, "--baseline-file", str(baseline), "--update-baseline") == 0
    first = capsys.readouterr()
    assert "add-a-node" in first.out and "(none yet)" in first.out and "baseline written to" in first.out
    assert "custom agent command: cost not known" in first.err
    assert eval_baseline.read_baseline("engine", "haiku", str(baseline), None).record["scenarios"]["add-a-node"]["passes"] == 1

    assert cli(tmp_path, editor, folder, "--baseline-file", str(baseline), "--json", str(tmp_path / "report.json")) == 0
    second = capsys.readouterr().out
    assert "no regression against the baseline" in second and "(none yet)" not in second
    report = json.loads((tmp_path / "report.json").read_text(encoding="utf-8"))
    assert report["comparison"]["scenarios"]["add-a-node"]["status"] == "same" and report["record"]["toolsListBytes"] > 0
    assert "token" not in json.dumps(report).lower()

    monkeypatch.setenv("FAKE_AGENT_MODE", "idle")
    assert cli(tmp_path, editor, folder, "--baseline-file", str(baseline)) == mcp_eval.EXIT_REGRESSION
    third = capsys.readouterr().out
    assert "BROKEN" in third and "REGRESSION: add-a-node passed in the baseline" in third


def test_a_scenario_the_baseline_lacks_is_new_and_no_regression(tmp_path, editor, folder, capsys):
    baseline = tmp_path / "baseline.md"
    assert cli(tmp_path, editor, folder, "--baseline-file", str(baseline), "--update-baseline") == 0
    write_scenarios(folder, SCENARIO, {**SCENARIO, "id": "second"})
    assert cli(tmp_path, editor, folder, "--baseline-file", str(baseline), "--only", "second") == 0
    assert "NEW" in capsys.readouterr().out


def test_the_price_is_told_first_and_a_no_stops_before_any_run(tmp_path, editor, folder, capsys, monkeypatch):
    monkeypatch.setattr(mcp_eval.shutil, "which", lambda name: "/usr/bin/claude")
    monkeypatch.setattr(sys, "stdin", Terminal("n\n"))
    code = mcp_eval.main(["--exe", str(editor), "--scenarios", str(folder), "--scratch", str(tmp_path / "scratch"), "--repeat", "2"])
    err = capsys.readouterr().err
    assert code == mcp_eval.EXIT_BAD_INPUT
    assert "1 scenarios x 2 runs, model haiku, at most $1.00 (0.5 cap per scenario)" in err and "nothing was run" in err
    assert not (tmp_path / "scratch").exists()


def test_the_price_names_the_typical_cost_of_the_baseline(tmp_path, editor, folder, capsys, monkeypatch):
    baseline = tmp_path / "baseline.md"
    assert cli(tmp_path, editor, folder, "--baseline-file", str(baseline), "--update-baseline") == 0
    capsys.readouterr()
    monkeypatch.setattr(mcp_eval.shutil, "which", lambda name: "/usr/bin/claude")
    monkeypatch.setattr(sys, "stdin", Terminal("no\n"))
    mcp_eval.main(["--exe", str(editor), "--scenarios", str(folder), "--baseline-file", str(baseline)])
    assert "typical $0.01 (the baseline's mean cost)" in capsys.readouterr().err


def test_no_terminal_and_no_yes_is_exit_2_and_asks_nothing(tmp_path, editor, folder, capsys, monkeypatch):
    monkeypatch.setattr(mcp_eval.shutil, "which", lambda name: "/usr/bin/claude")
    monkeypatch.setattr(sys, "stdin", io.StringIO(""))
    code = mcp_eval.main(["--exe", str(editor), "--scenarios", str(folder), "--scratch", str(tmp_path / "scratch")])
    err = capsys.readouterr().err
    assert code == mcp_eval.EXIT_BAD_INPUT and "pass --yes" in err and "at most $0.50" in err


def test_a_missing_claude_or_a_missing_executable_is_a_skip(tmp_path, editor, folder, capsys, monkeypatch):
    monkeypatch.setattr(mcp_eval.shutil, "which", lambda name: None)
    assert mcp_eval.main(["--exe", str(editor), "--scenarios", str(folder), "--yes"]) == mcp_eval.EXIT_SKIPPED
    assert capsys.readouterr().out.startswith("skip: the `claude` command is not on PATH")
    assert cli(tmp_path, tmp_path / "no-such-editor", folder) == mcp_eval.EXIT_SKIPPED
    assert "skip: no executable" in capsys.readouterr().out


def test_list_needs_no_executable_and_a_bad_selection_is_exit_2(folder, capsys):
    assert mcp_eval.main(["--scenarios", str(folder), "--list"]) == 0
    assert "add-a-node" in capsys.readouterr().out
    assert mcp_eval.main(["--scenarios", str(folder), "--list", "--only", "nope"]) == mcp_eval.EXIT_BAD_INPUT
    assert "unknown scenarios: nope" in capsys.readouterr().err
    assert mcp_eval.main(["--scenarios", str(folder), "--list", "--group", "assets"]) == mcp_eval.EXIT_BAD_INPUT
    assert mcp_eval.main(["--scenarios", str(folder / "missing"), "--list"]) == mcp_eval.EXIT_BAD_INPUT


def test_validate_proves_a_good_scenario_and_refuses_a_vacuous_one(tmp_path, editor, folder, capsys):
    assert mcp_eval.main(["--exe", str(editor), "--scenarios", str(folder), "--scratch", str(tmp_path / "scratch"), "--validate"]) == 0
    assert "1 of 1 scenarios proven" in capsys.readouterr().out
    write_scenarios(folder, SCENARIO, VACUOUS)
    assert mcp_eval.main(["--exe", str(editor), "--scenarios", str(folder), "--scratch", str(tmp_path / "scratch"), "--validate"]) == mcp_eval.EXIT_FAILED
    assert "NOT OK  already-true: vacuous scenario" in capsys.readouterr().out


def test_a_run_that_could_not_be_carried_out_is_exit_1_and_writes_no_baseline(tmp_path, folder, capsys):
    broken = write_executable(tmp_path / "bin" / "Broken", "import sys\nsys.exit(3)\n")
    baseline = tmp_path / "baseline.md"
    assert cli(tmp_path, broken, folder, "--baseline-file", str(baseline), "--update-baseline") == mcp_eval.EXIT_FAILED
    captured = capsys.readouterr()
    assert "ERROR add-a-node" in captured.out and "not written to the baseline" in captured.err
    assert not baseline.exists()


@pytest.fixture
def store(monkeypatch):
    """The store as a few functions: nothing is written anywhere."""
    state = {"writes": [], "down": False}

    def read(name, env_file=None):
        if state["down"]:
            raise perf_baseline.StoreError("the todo service does not answer (--baseline-file F uses a local baseline file instead)")
        return None

    monkeypatch.setattr(perf_baseline, "read_store", read)
    monkeypatch.setattr(perf_baseline, "require_area", lambda area, env_file=None: None)
    monkeypatch.setattr(perf_baseline, "write_store", lambda name, content, env_file=None, actor="perf", kind="owner": state["writes"].append((name, actor)) or "written")
    return state


def test_an_update_into_the_store_is_named_for_the_area_and_the_model(tmp_path, editor, folder, store, capsys):
    assert cli(tmp_path, editor, folder, "--update-baseline", "--model", "sonnet", "--area", "engine") == 0
    assert store["writes"] == [("mcp-eval-baseline-engine-sonnet.md", "mcp-eval")]
    assert "baseline: written" in capsys.readouterr().out


def test_an_unreadable_store_leaves_a_run_with_no_baseline_and_an_update_writes_nothing(tmp_path, editor, folder, store, capsys):
    store["down"] = True
    assert cli(tmp_path, editor, folder, "--json", str(tmp_path / "report.json")) == 0
    captured = capsys.readouterr()
    assert "baseline unavailable, nothing is compared" in captured.err and "(unavailable: nothing compared)" in captured.out
    assert "does not answer" in json.loads((tmp_path / "report.json").read_text(encoding="utf-8"))["baselineError"]

    assert cli(tmp_path, editor, folder, "--update-baseline") == mcp_eval.EXIT_FAILED
    assert "does not answer" in capsys.readouterr().err
    assert store["writes"] == []


def test_the_default_threshold_is_the_reports(tmp_path):
    assert mcp_eval.parse_arguments([]).threshold_percent == eval_report.DEFAULT_THRESHOLD_PERCENT


def test_the_game_of_a_preset_is_the_scenarios_own_and_game_or_exe_name_one_for_all(tmp_path):
    plain = eval_scenarios.load_all(write_scenarios(tmp_path / "a", SCENARIO))[0]
    in_project = replace(plain, project="echo-bells", untouched=["config/SceneConfig.xml"])
    in_checkout = replace(plain, checkout="BagiDemo", untouched=["CLAUDE.md"])
    args = mcp_eval.parse_arguments(["--preset", "p"])
    assert [mcp_eval.game_of(args, item) for item in (plain, in_project, in_checkout)] == ["BagiStress", "BagiPlayer", "BagiDemo"]
    one = mcp_eval.parse_arguments(["--preset", "p", "--game", "Mine"])
    assert [mcp_eval.game_of(one, item) for item in (plain, in_project, in_checkout)] == ["Mine"] * 3
    assert {mcp_eval.executable(mcp_eval.parse_arguments(["--exe", "/x/Fixed"]), item) for item in (plain, in_project, in_checkout)} == {Path("/x/Fixed")}


def test_a_scenario_whose_build_is_missing_is_skipped_with_the_usual_line_and_the_others_stay(tmp_path, monkeypatch, capsys):
    plain = eval_scenarios.load_all(write_scenarios(tmp_path / "a", SCENARIO))[0]
    in_project = replace(plain, id="in-project", project="echo-bells", untouched=["config/SceneConfig.xml"])
    in_checkout = replace(plain, id="in-checkout", checkout="BagiDemo", untouched=["CLAUDE.md"])
    (tmp_path / "bin").mkdir()
    (tmp_path / "bin" / "BagiStress").write_text("", encoding="utf-8")
    monkeypatch.setattr(mcp_eval, "preset_executable", lambda preset, game: tmp_path / "bin" / game)
    args = mcp_eval.parse_arguments(["--preset", "p"])
    assert mcp_eval.runnable(args, [plain, in_project, in_checkout]) == [(plain, tmp_path / "bin" / "BagiStress")]
    skipped = capsys.readouterr().out
    assert skipped.count("skip: no executable") == 2 and "BagiPlayer" in skipped and "BagiDemo" in skipped
