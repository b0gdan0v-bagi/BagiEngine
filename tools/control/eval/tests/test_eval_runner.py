"""The editor session and the scenario run of the eval: eval_runner.py, over a fake editor and a fake agent (no model, no real editor)."""

import json
import os
import shlex
import subprocess
import sys
import time
import urllib.request
from dataclasses import asdict, replace
from pathlib import Path

import pytest

import eval_agent
import eval_runner
from eval_scenarios import Call, Check, EvalScenario
from fake_executable import run_script, write_executable

HERE = Path(__file__).resolve().parent
FAKE_EDITOR = HERE / "fake_editor.py"
FAKE_AGENT = HERE / "fake_agent.py"
QUICK = eval_runner.Timeouts(startup=20.0, call=20.0, shutdown=10.0)
ADDED_NODE = {"/nodes/1/name": "Added"}
NODE_CHECK = Check("scene_tree", {"pointers": ADDED_NODE})
ADD_CALL = Call("scene_add_node", {"name": "Added"})


@pytest.fixture
def editor(tmp_path):
    return write_executable(tmp_path / "bin" / "FakeEditor", run_script(FAKE_EDITOR))


@pytest.fixture
def scratch(tmp_path):
    return tmp_path / "scratch"


@pytest.fixture
def agent():
    return agent_with()


def agent_with(calls: int = 1) -> eval_agent.AgentSettings:
    """The fake agent as a custom command; `calls` is how many times it adds a node."""
    command = f"{shlex.quote(Path(sys.executable).as_posix())} {shlex.quote(FAKE_AGENT.as_posix())} {{mcp_config}} {{prompt}} {calls}"
    return eval_agent.AgentSettings(command_template=command)


def scenario(**changes) -> EvalScenario:
    base = EvalScenario(
        id="add-a-node",
        group="scenes-ui",
        title="Add a node",
        prompt="add a node",
        checks=[NODE_CHECK],
        solution=[ADD_CALL],
        budget_calls=4,
        timeout_seconds=30.0,
    )
    return replace(base, **changes)


def test_an_agent_that_does_the_work_passes_and_is_counted(editor, scratch, agent):
    result = eval_runner.run_scenario(editor, scenario(), agent, scratch, QUICK)
    assert result.error is None
    assert result.passed and result.failures == []
    assert result.journal.calls == 1 and result.journal.byTool == {"scene_add_node": 1} and result.journal.failed == 0
    assert result.withinBudget and not result.timedOut
    assert result.agent.turns == 2 and result.agent.costUsd == pytest.approx(0.0123) and result.agent.answerBytes > 0
    assert result.toolsListBytes > 0
    assert result.editorProblems == []


def test_an_agent_that_does_nothing_fails_the_checks_and_says_which(editor, scratch, agent, monkeypatch):
    monkeypatch.setenv("FAKE_AGENT_MODE", "idle")
    result = eval_runner.run_scenario(editor, scenario(), agent, scratch, QUICK)
    assert result.error is None and not result.passed
    assert result.journal.calls == 0
    assert len(result.failures) == 1 and "scene_tree" in result.failures[0]


def test_calls_over_the_budget_are_shown_and_do_not_fail_the_scenario(editor, scratch, agent):
    result = eval_runner.run_scenario(editor, scenario(budget_calls=1), agent, scratch, QUICK)
    assert result.passed and result.withinBudget
    over = eval_runner.run_scenario(editor, scenario(budget_calls=1), agent_with(calls=2), scratch, QUICK)
    assert over.passed and over.journal.calls == 2 and not over.withinBudget


def test_a_cannot_line_of_the_answer_is_kept(editor, scratch, agent):
    result = eval_runner.run_scenario(editor, scenario(prompt="play it, you cannot skip"), agent, scratch, QUICK)
    assert result.agent.couldNot == ["play the scene"]


@pytest.mark.skipif(sys.platform == "win32", reason="process groups")
def test_an_agent_that_hangs_is_killed_with_what_it_started(editor, scratch, agent, tmp_path, monkeypatch):
    pid_file = tmp_path / "pids"
    monkeypatch.setenv("FAKE_AGENT_MODE", "hang")
    monkeypatch.setenv("FAKE_AGENT_PID_FILE", str(pid_file))
    started = time.monotonic()
    result = eval_runner.run_scenario(editor, scenario(timeout_seconds=1.0), agent, scratch, QUICK)
    assert time.monotonic() - started < 15
    assert result.timedOut and not result.passed and result.error is None
    for pid in (int(text) for text in pid_file.read_text().split()):
        assert wait_until_gone(pid), f"process {pid} is still alive"


AGENT_TIMEOUT = 30.0  # a value no other wait of the runner uses, so the test can tell the wait for the agent


@pytest.mark.skipif(sys.platform == "win32", reason="process groups")
def test_an_interrupted_run_kills_the_agent_and_removes_the_folder(editor, scratch, agent, tmp_path, monkeypatch):
    pid_file = tmp_path / "pids"
    monkeypatch.setenv("FAKE_AGENT_MODE", "hang")
    monkeypatch.setenv("FAKE_AGENT_PID_FILE", str(pid_file))

    real_wait = subprocess.Popen.wait
    waits_of_the_agent = []

    def interrupted_wait(self, timeout=None):
        if timeout != AGENT_TIMEOUT or waits_of_the_agent:
            return real_wait(self, timeout)
        waits_of_the_agent.append(self)
        deadline = time.monotonic() + 10
        while len(pid_file.read_text().split() if pid_file.exists() else []) < 2 and time.monotonic() < deadline:
            time.sleep(0.05)
        raise KeyboardInterrupt

    monkeypatch.setattr(subprocess.Popen, "wait", interrupted_wait)
    with pytest.raises(KeyboardInterrupt):
        eval_runner.run_scenario(editor, scenario(timeout_seconds=AGENT_TIMEOUT), agent, scratch, QUICK)
    pids = [int(text) for text in pid_file.read_text().split()]
    assert len(pids) == 2
    for pid in pids:
        assert wait_until_gone(pid), f"process {pid} is still alive"
    assert list(scratch.iterdir()) == []


def wait_until_gone(pid: int) -> bool:
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            return True
        time.sleep(0.05)
    return False


def test_an_agent_that_crashes_leaves_a_finished_false_run_and_its_exit_code(editor, scratch, agent, monkeypatch):
    monkeypatch.setenv("FAKE_AGENT_MODE", "crash")
    result = eval_runner.run_scenario(editor, scenario(), agent, scratch, QUICK)
    assert not result.passed and result.error is None
    assert result.agentExitCode == 5 and result.agent.finished is False


def test_an_agent_command_that_cannot_run_is_an_error_result(editor, scratch):
    broken = eval_agent.AgentSettings(command_template="/no/such/agent {prompt}")
    result = eval_runner.run_scenario(editor, scenario(), broken, scratch, QUICK)
    assert not result.passed and "cannot start the agent" in result.error


def test_an_editor_that_exits_at_once_is_an_error_result(editor, scratch, agent, monkeypatch):
    monkeypatch.setenv("FAKE_EDITOR_EXIT", "1")
    result = eval_runner.run_scenario(editor, scenario(), agent, scratch, eval_runner.Timeouts(startup=10.0))
    assert not result.passed and result.agent is None
    assert "exited" in result.error


def test_an_editor_that_does_not_exist_is_an_error_result(tmp_path, scratch, agent):
    result = eval_runner.run_scenario(tmp_path / "missing", scenario(), agent, scratch, QUICK)
    assert not result.passed and "cannot start" in result.error


def test_a_refused_setup_call_is_an_error_result(editor, scratch, agent):
    result = eval_runner.run_scenario(editor, scenario(setup=[Call("no_such_method")]), agent, scratch, QUICK)
    assert not result.passed and "setup call 1" in result.error and result.agent is None


def test_the_token_is_in_no_result_log_or_journal_and_the_config_is_private(editor, scratch, agent):
    result = eval_runner.run_scenario(editor, scenario(), agent, scratch, QUICK, keep=True)
    folder = Path(result.folder)
    token = (folder / "editor" / "mcp-token").read_text().strip()
    assert token
    assert token not in json.dumps(asdict(result))
    for name in ("editor.log", "agent.stream", "agent.err"):
        assert token not in (folder / name).read_text()
    for journal in (folder / "editor" / "journal").glob("mcp-*.jsonl"):
        assert token not in journal.read_text()
    config = folder / "mcp-config.json"
    assert token in config.read_text()
    if sys.platform != "win32":
        assert config.stat().st_mode & 0o077 == 0


def test_the_agent_does_not_see_the_variables_that_point_at_an_editor(editor, scratch, agent, monkeypatch):
    monkeypatch.setenv("BAGI_EDITOR_DIR", str(scratch / "someone-elses"))
    monkeypatch.setenv("BAGI_MCP_TOKEN", "someone-elses-token")
    result = eval_runner.run_scenario(editor, scenario(), agent, scratch, QUICK)
    assert "editor variables seen: no" in result.agent.finalText
    assert result.passed and result.journal.calls == 1  # the editor used its own folder, not the one of the environment


PROJECT_FILE = "config/SceneConfig.xml"


def project_scenario(**changes) -> EvalScenario:
    return scenario(project="echo-bells", untouched=[PROJECT_FILE, "assets/scripts/echo_bells.luau"], **changes)


def test_a_project_run_opens_the_project_in_the_editor_and_works_in_its_folder(editor, scratch, agent):
    checks = [Check("status", {"pointers": {"/project": "{tmp}/project"}}), NODE_CHECK]
    result = eval_runner.run_scenario(editor, project_scenario(checks=checks), agent, scratch, QUICK)
    assert result.passed, result.failures
    assert "AGENTS.md here: yes" in result.agent.finalText  # the agent's working folder is the project made from the template
    assert "mcp variables are the config's: yes" in result.agent.finalText  # `.mcp.json` reads these two
    assert "editor variables seen: yes" in result.agent.finalText


def test_an_agent_that_edits_a_listed_file_by_hand_fails_even_when_the_checks_pass(editor, scratch, agent, monkeypatch):
    monkeypatch.setenv("FAKE_AGENT_MODE", "edit")
    monkeypatch.setenv("FAKE_AGENT_EDIT", PROJECT_FILE)
    checks = [Check("status", {"pointers": {"/project": "{tmp}/project"}})]  # holds whatever the agent does
    result = eval_runner.run_scenario(editor, project_scenario(checks=checks), agent, scratch, QUICK)
    assert result.error is None and not result.passed
    assert len(result.failures) == 1 and PROJECT_FILE in result.failures[0] and "changed by hand" in result.failures[0]


def test_an_agent_that_edits_a_file_not_listed_is_not_judged_for_it(editor, scratch, agent, monkeypatch):
    monkeypatch.setenv("FAKE_AGENT_MODE", "edit")
    monkeypatch.setenv("FAKE_AGENT_EDIT", "notes.txt")
    checks = [Check("status", {"pointers": {"/project": "{tmp}/project"}})]
    assert eval_runner.run_scenario(editor, project_scenario(checks=checks), agent, scratch, QUICK).passed


def test_a_scenario_without_a_project_runs_as_before(editor, scratch, agent):
    result = eval_runner.run_scenario(editor, scenario(checks=[Check("status", {"pointers": {"/project": None}}), NODE_CHECK]), agent, scratch, QUICK)
    assert result.passed, result.failures
    assert "AGENTS.md here: no" in result.agent.finalText and "editor variables seen: no" in result.agent.finalText


def test_validate_proves_a_project_scenario(editor, scratch):
    result = eval_runner.validate_scenario(editor, project_scenario(), scratch, QUICK)
    assert result.ok and result.problems == [] and result.error is None


def test_the_flags_the_overlay_and_the_scratch_folder_reach_the_editor(editor, scratch, agent):
    checks = [
        Check("status", {"pointers": {"/overlay": "{tmp}/overlay", "/extra": "{tmp}/extra"}}),
        NODE_CHECK,
    ]
    result = eval_runner.run_scenario(editor, scenario(checks=checks, flags=["--fake-extra={tmp}/extra"]), agent, scratch, QUICK)
    assert result.passed, result.failures


def test_the_scratch_folder_is_removed_afterwards_and_kept_on_request(editor, scratch, agent):
    gone = eval_runner.run_scenario(editor, scenario(), agent, scratch, QUICK)
    assert gone.folder is None and list(scratch.iterdir()) == []
    kept = eval_runner.run_scenario(editor, scenario(), agent, scratch, QUICK, keep=True)
    assert Path(kept.folder).is_dir() and Path(kept.folder).parent == scratch


def test_a_scratch_folder_inside_a_git_work_tree_is_refused(editor, tmp_path, agent):
    repository = tmp_path / "repository"
    repository.mkdir()
    subprocess.run(["git", "init", "-q", str(repository)], check=True)
    result = eval_runner.run_scenario(editor, scenario(), agent, repository / "scratch", QUICK)
    assert not result.passed and "git work tree" in result.error


def test_a_port_taken_at_the_start_is_retried_once(editor, scratch, agent, tmp_path, monkeypatch):
    marker = tmp_path / "taken"
    monkeypatch.setenv("FAKE_EDITOR_PORT_TAKEN_FILE", str(marker))
    result = eval_runner.run_scenario(editor, scenario(), agent, scratch, QUICK)
    assert marker.exists()
    assert result.passed and result.error is None


def test_warnings_of_the_editor_are_kept_and_are_no_failure(editor, scratch, agent, monkeypatch):
    monkeypatch.setenv("FAKE_EDITOR_WARN", "1")
    result = eval_runner.run_scenario(editor, scenario(), agent, scratch, QUICK)
    assert result.passed
    assert any("a fake warning" in line for line in result.editorProblems)


def test_validate_proves_a_scenario_that_fails_before_and_passes_after_the_solution(editor, scratch):
    result = eval_runner.validate_scenario(editor, scenario(), scratch, QUICK)
    assert result.ok and result.problems == [] and result.error is None


def test_validate_refuses_a_vacuous_scenario(editor, scratch):
    vacuous = scenario(checks=[Check("scene_tree", {"pointers": {"/nodes/0/name": "Root"}})], solution=[])
    result = eval_runner.validate_scenario(editor, vacuous, scratch, QUICK)
    assert not result.ok and any("vacuous scenario" in problem for problem in result.problems)


def test_validate_names_a_check_the_solution_does_not_satisfy(editor, scratch):
    result = eval_runner.validate_scenario(editor, scenario(solution=[Call("ping")]), scratch, QUICK)
    assert not result.ok and any("the solution leaves a check failing" in problem for problem in result.problems)


def test_validate_reports_a_solution_the_editor_refuses_as_an_error(editor, scratch):
    result = eval_runner.validate_scenario(editor, scenario(solution=[Call("no_such_method")]), scratch, QUICK)
    assert not result.ok and "solution call 1" in result.error


def test_the_editor_is_gone_after_the_run_and_its_log_is_kept_with_the_folder(editor, scratch, agent):
    result = eval_runner.run_scenario(editor, scenario(), agent, scratch, QUICK, keep=True)
    folder = Path(result.folder)
    log = (folder / "editor.log").read_text()
    url = next(line for line in log.splitlines() if "MCP: listening on" in line).split("on ")[1]
    with pytest.raises(OSError):
        urllib.request.urlopen(url, timeout=2)
