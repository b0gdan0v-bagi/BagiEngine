"""The scenario files of the MCP eval: what a file may say, and the judging of checks over a fake control server."""

import json
from pathlib import Path

import pytest

import eval_scenarios
from bagi_control_client import BagiControlClient
from eval_scenarios import CheckReport, EvalScenarioError
from fake_control_server import FakeControlServer, FakeError


def scenario_line(**changes) -> dict:
    line = {
        "id": "rename-node",
        "group": "scenes-ui",
        "title": "Rename a node",
        "prompt": "Call the node Hero.",
        "flags": ["--window={tmp}/w"],
        "setup": [{"method": "scene_add_node", "params": {"name": "Old"}}],
        "checks": [{"method": "scene_tree", "expect": {"pointers": {"/nodes/0/name": "Hero"}}, "note": "renamed"}],
        "solution": [{"method": "scene_rename_node", "params": {"node": "Old", "name": "Hero"}}],
        "budget": {"calls": 4},
    }
    line.update(changes)
    return line


def write_file(folder: Path, name: str, *lines) -> Path:
    path = folder / name
    path.write_text("\n".join(line if isinstance(line, str) else json.dumps(line) for line in lines) + "\n", encoding="utf-8")
    return path


def refusal(path: Path) -> EvalScenarioError:
    with pytest.raises(EvalScenarioError) as raised:
        eval_scenarios.load(path)
    return raised.value


@pytest.fixture
def editor():
    """A control server whose one node can be renamed; `names` is what a check reads back."""
    state = {"name": "Old", "calls": []}

    def handler(method, params):
        state["calls"].append(method)
        if method == "scene_tree":
            return {"nodes": [{"name": state["name"], "path": state["name"]}]}
        if method == "scene_rename_node":
            state["name"] = params["name"]
            return {}
        if method == "scene_add_node":
            return {}
        raise FakeError("unknown_method", method)

    server = FakeControlServer(handler)
    port = server.start()
    client = BagiControlClient(port=port)
    client.connect()
    yield client, state
    client.close()
    server.stop()


# --- loading ---


def test_a_good_file_loads_with_its_defaults(tmp_path):
    minimal = scenario_line(id="second")
    for member in ("flags", "setup"):
        del minimal[member]
    path = write_file(tmp_path, "scenes-ui.jsonl", scenario_line(), "", minimal)

    first, second = eval_scenarios.load(path)

    assert (first.id, first.group, first.budget_calls, first.flags) == ("rename-node", "scenes-ui", 4, ["--window={tmp}/w"])
    assert first.checks[0].note == "renamed" and first.setup[0].method == "scene_add_node"
    assert first.source.endswith("scenes-ui.jsonl:1") and second.source.endswith("scenes-ui.jsonl:3")
    assert second.flags == [] and second.setup == [] and second.timeout_seconds == eval_scenarios.DEFAULT_TIMEOUT_SECONDS


@pytest.mark.parametrize(
    "line, reason",
    [
        (scenario_line(colour="red"), "unknown member \"colour\""),
        (scenario_line(checks=[{"method": "status", "expect": {}}]), "vacuous"),
        (scenario_line(checks=[{"method": "status", "expect": {"logClean": True}}]), "cannot use expect.logClean"),
        (scenario_line(checks=[{"method": "status", "expect": {"equal": []}}]), "expect.equal"),
        (scenario_line(checks=[]), "\"checks\" is empty"),
        (scenario_line(checks=[{"method": "status"}]), "needs \"expect\""),
        (scenario_line(budget={"calls": 0}), "positive integer"),
        (scenario_line(budget={"calls": True}), "positive integer"),
        (scenario_line(budget=5), "\"budget\" has to be an object"),
        (scenario_line(id="Bad Id"), "\"id\" has to match"),
        (scenario_line(group="assets"), "a group is the file's name"),
        (scenario_line(flags="--x"), "\"flags\""),
        (scenario_line(setup=[{"method": "x", "extra": 1}]), "unknown member \"extra\""),
        (scenario_line(solution=[{"params": {}}]), "needs \"method\""),
        (scenario_line(timeoutSeconds=0), "timeoutSeconds"),
        (scenario_line(prompt="  "), "\"prompt\""),
    ],
)
def test_a_scenario_that_breaks_the_format_is_refused_with_its_line(tmp_path, line, reason):
    error = refusal(write_file(tmp_path, "scenes-ui.jsonl", scenario_line(id="fine"), line))
    assert reason in str(error)
    assert error.line == 2 and "scenes-ui.jsonl:2:" in str(error)


PROJECT = {"project": "echo-bells", "untouched": ["config/SceneConfig.xml", "assets/scripts/echo_bells.luau"]}


def test_a_project_scenario_keeps_its_template_and_its_untouched_files(tmp_path):
    (item,) = eval_scenarios.load(write_file(tmp_path, "scenes-ui.jsonl", scenario_line(**PROJECT)))
    assert item.project == "echo-bells" and item.untouched == PROJECT["untouched"]
    plain = eval_scenarios.load(write_file(tmp_path, "scenes-ui.jsonl", scenario_line()))[0]
    assert plain.project is None and plain.untouched == []


@pytest.mark.parametrize(
    "members, reason",
    [
        ({"project": "echo-bells"}, "\"untouched\" is missing"),
        ({"untouched": ["config/SceneConfig.xml"]}, "\"project\" is missing"),
        ({**PROJECT, "project": "no-such-game"}, "a template of the player"),
        ({**PROJECT, "project": ""}, "\"project\" has to be a non-empty string"),
        ({**PROJECT, "untouched": []}, "\"untouched\" is empty"),
        ({**PROJECT, "untouched": "config/SceneConfig.xml"}, "\"untouched\" has to be a list"),
        ({**PROJECT, "untouched": [3]}, "a list of file names"),
        ({**PROJECT, "untouched": ["/etc/hosts"]}, "a path inside the project"),
        ({**PROJECT, "untouched": ["config/../project.xml"]}, "a path inside the project"),
        ({**PROJECT, "untouched": ["config\\SceneConfig.xml"]}, "a path inside the project"),
        ({**PROJECT, "untouched": ["config/NoSuchFile.xml"]}, "would compare nothing"),
        ({**PROJECT, "untouched": ["config/SceneConfig.xml", "config/SceneConfig.xml"]}, "twice"),
    ],
)
def test_a_project_member_that_would_judge_nothing_or_reach_outside_is_refused(tmp_path, members, reason):
    assert reason in str(refusal(write_file(tmp_path, "scenes-ui.jsonl", scenario_line(**members))))


CHECKOUT = {"checkout": "BagiDemo", "untouched": ["tools/demo/config/SceneConfig.xml"]}


def test_a_checkout_scenario_keeps_its_executable_and_its_untouched_files(tmp_path):
    (item,) = eval_scenarios.load(write_file(tmp_path, "scenes-ui.jsonl", scenario_line(**CHECKOUT)))
    assert item.checkout == "BagiDemo" and item.project is None and item.untouched == CHECKOUT["untouched"]


@pytest.mark.parametrize(
    "members, reason",
    [
        ({**CHECKOUT, "project": "echo-bells"}, "exclude each other"),
        ({"checkout": "BagiDemo"}, "\"untouched\" is missing"),
        ({"checkout": "", "untouched": CHECKOUT["untouched"]}, "\"checkout\" has to be a non-empty string"),
        ({**CHECKOUT, "untouched": []}, "\"untouched\" is empty"),
        ({**CHECKOUT, "untouched": ["tools/demo/config/NoSuchFile.xml"]}, "the checkout has no file"),
        ({**CHECKOUT, "untouched": ["tools/../CLAUDE.md"]}, "a path inside the checkout"),
        ({**CHECKOUT, "untouched": ["/etc/hosts"]}, "a path inside the checkout"),
        ({**CHECKOUT, "untouched": ["CLAUDE.md", "CLAUDE.md"]}, "twice"),
    ],
)
def test_a_checkout_member_that_would_judge_nothing_or_reach_outside_is_refused(tmp_path, members, reason):
    assert reason in str(refusal(write_file(tmp_path, "scenes-ui.jsonl", scenario_line(**members))))


def test_changed_files_names_what_was_edited_or_deleted_and_nothing_else(tmp_path):
    (tmp_path / "a.xml").write_bytes(b"one")
    (tmp_path / "b.xml").write_bytes(b"two")
    before = eval_scenarios.read_files(tmp_path, ["a.xml", "b.xml", "missing.xml"])
    assert before == {"a.xml": b"one", "b.xml": b"two", "missing.xml": None}
    assert eval_scenarios.changed_files(before, tmp_path) == []
    (tmp_path / "a.xml").write_bytes(b"one ")
    (tmp_path / "b.xml").unlink()
    (tmp_path / "missing.xml").write_bytes(b"")
    failures = eval_scenarios.changed_files(before, tmp_path)
    assert [text.split()[1] for text in failures] == ["a.xml", "b.xml", "missing.xml"]
    assert "changed" in failures[0] and "deleted" in failures[1]


def test_a_missing_member_is_named(tmp_path):
    line = scenario_line()
    del line["solution"]
    assert "needs \"solution\"" in str(refusal(write_file(tmp_path, "scenes-ui.jsonl", line)))


def test_a_line_that_is_not_json_names_file_and_line(tmp_path):
    error = refusal(write_file(tmp_path, "scenes-ui.jsonl", scenario_line(), "{not json"))
    assert error.line == 2 and "not JSON" in str(error)


def test_a_line_that_is_not_an_object_is_refused(tmp_path):
    assert "JSON object" in str(refusal(write_file(tmp_path, "scenes-ui.jsonl", "[1]")))


def test_a_duplicate_id_in_one_file_is_refused(tmp_path):
    error = refusal(write_file(tmp_path, "scenes-ui.jsonl", scenario_line(), scenario_line()))
    assert error.line == 2 and "duplicate id" in str(error)


def test_a_duplicate_id_over_two_files_is_refused(tmp_path):
    write_file(tmp_path, "scenes-ui.jsonl", scenario_line())
    write_file(tmp_path, "assets.jsonl", scenario_line(group="assets"))
    with pytest.raises(EvalScenarioError, match="duplicate id \"rename-node\""):
        eval_scenarios.load_all(tmp_path)


def test_load_all_reads_the_files_in_name_order_and_ignores_other_files(tmp_path):
    write_file(tmp_path, "scenes-ui.jsonl", scenario_line())
    write_file(tmp_path, "assets.jsonl", scenario_line(id="an-asset", group="assets"))
    (tmp_path / "notes.txt").write_text("not a scenario file")
    assert [item.id for item in eval_scenarios.load_all(tmp_path)] == ["an-asset", "rename-node"]


def test_a_missing_folder_is_refused(tmp_path):
    with pytest.raises(EvalScenarioError, match="does not exist"):
        eval_scenarios.load_all(tmp_path / "nowhere")


# --- {tmp} ---


def test_tmp_is_expanded_in_flags_and_in_every_string_of_the_calls(tmp_path):
    line = scenario_line(
        setup=[{"method": "doc_open", "params": {"path": "{tmp}/a.xml", "list": ["{tmp}"]}}],
        checks=[{"method": "doc_get", "params": {"path": "{tmp}/a.xml"}, "expect": {"equal": {"file": "{tmp}/a.xml"}}}],
        solution=[{"method": "doc_save", "params": {"count": 3}}],
    )
    item = eval_scenarios.load(write_file(tmp_path, "scenes-ui.jsonl", line))[0]

    expanded = eval_scenarios.expand_tmp(item, "/scratch/1")

    assert expanded.flags == ["--window=/scratch/1/w"]
    assert expanded.setup[0].params == {"path": "/scratch/1/a.xml", "list": ["/scratch/1"]}
    assert expanded.checks[0].params == {"path": "/scratch/1/a.xml"}
    assert expanded.checks[0].expect == {"equal": {"file": "/scratch/1/a.xml"}}
    assert expanded.solution[0].params == {"count": 3}
    assert item.flags == ["--window={tmp}/w"]


# --- judging ---


def load_one(tmp_path, **changes):
    return eval_scenarios.load(write_file(tmp_path, "scenes-ui.jsonl", scenario_line(**changes)))[0]


def test_judge_fails_before_the_solution_and_passes_after(tmp_path, editor):
    client, _ = editor
    item = load_one(tmp_path)
    eval_scenarios.run_setup(client, item)

    before = eval_scenarios.judge(client, item)
    assert not before.passed and len(before.failures) == 1
    assert "check 1 (renamed): scene_tree" in before.failures[0] and "/nodes/0/name" in before.failures[0]

    eval_scenarios.run_solution(client, item)
    assert eval_scenarios.judge(client, item) == CheckReport(True, [])


def test_judge_keeps_the_first_failing_expectation_of_each_check(tmp_path, editor):
    client, _ = editor
    checks = [
        {"method": "scene_tree", "expect": {"pointers": {"/nodes/0/name": "A", "/nodes/0/path": "B"}}},
        {"method": "scene_tree", "expect": {"pointers": {"/nodes/0/name": "Old"}}},
        {"method": "scene_tree", "expect": {"equal": {"nodes": []}}},
    ]
    report = eval_scenarios.judge(client, load_one(tmp_path, checks=checks))
    assert len(report.failures) == 2 and "check 1" in report.failures[0] and "check 3" in report.failures[1]
    assert report.failures[0].count("expected pointers") == 1


def test_a_check_can_expect_an_error(tmp_path, editor):
    client, _ = editor
    checks = [{"method": "no_such_method", "expect": {"error": "unknown_method"}}]
    assert eval_scenarios.judge(client, load_one(tmp_path, checks=checks)).passed
    checks = [{"method": "scene_tree", "expect": {"error": "unknown_method"}}]
    report = eval_scenarios.judge(client, load_one(tmp_path, checks=checks))
    assert not report.passed and "no error" in report.failures[0]


def test_an_unexpected_error_fails_the_check(tmp_path, editor):
    client, _ = editor
    checks = [{"method": "no_such_method", "expect": {"equal": {"a": 1}}}]
    report = eval_scenarios.judge(client, load_one(tmp_path, checks=checks))
    assert not report.passed and "unknown_method" in report.failures[0]


def test_a_setup_call_that_is_refused_stops_the_scenario(tmp_path, editor):
    client, _ = editor
    item = load_one(tmp_path, setup=[{"method": "no_such_method"}])
    with pytest.raises(EvalScenarioError, match="setup call 1 \\(no_such_method\\) was refused"):
        eval_scenarios.run_setup(client, item)


def test_a_solution_call_that_is_refused_is_an_error(tmp_path, editor):
    client, _ = editor
    item = load_one(tmp_path, solution=[{"method": "no_such_method"}])
    with pytest.raises(EvalScenarioError, match="solution call 1"):
        eval_scenarios.run_solution(client, item)
