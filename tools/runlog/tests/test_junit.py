"""parse_junit, gtest_cases and test_items over the output of ctest and gtest."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import parsers  # noqa: E402
from junit_fixture import CRASHING_SHARD, FAILING_SHARD, JUNIT, PASSING_SHARD, STOPPED_JUNIT, STOPPED_SHARD  # noqa: E402


def test_junit_entries_have_their_status_time_and_unescaped_output():
    entries = parsers.parse_junit(JUNIT)
    assert [(e["name"], e["seconds"], e["status"]) for e in entries] == [
        ("AlphaTests.Shard0", 1.5, "passed"),
        ("AlphaTests.Shard1", 2.0, "failed"),
        ("AlphaTests.Shard2", 9.0, "failed"),
        ("AlphaControlSmoke", 0.25, "skipped"),
        ("AlphaScenario.Open", 0.5, "passed"),
        ("AlphaTests.Shard3", 0.1, "passed"),
    ]
    assert "a < b" in entries[1]["output"]
    assert entries[3]["output"] == ""


def test_notrun_and_disabled_are_skipped_and_a_self_closing_case_is_read():
    text = '<testcase name="A" time="1" status="notrun"/>\n<testcase name="B" time="2" status="disabled"></testcase>'
    assert [(e["name"], e["status"]) for e in parsers.parse_junit(text)] == [("A", "skipped"), ("B", "skipped")]


def test_cases_of_a_passing_shard_with_a_parameter_and_a_skip():
    assert parsers.gtest_cases(PASSING_SHARD) == [
        ("AlphaTest.Works", 12, "passed"),
        ("BetaTest/0.Parameterised/1", 7, "passed"),
        ("BetaTest.Allocates", 3, "skipped"),
    ]


def test_the_summary_of_a_failing_shard_adds_no_cases():
    assert parsers.gtest_cases(FAILING_SHARD) == [("GammaTest.Fine", 1, "passed"), ("GammaTest.Breaks", 5, "failed")]


def test_a_run_with_no_result_is_the_crashed_case():
    assert parsers.gtest_cases(CRASHING_SHARD) == [("DeltaTest.Fine", 2, "passed"), ("DeltaTest.Crashes", 0, "failed")]


def test_an_output_ctest_cut_has_no_crashed_case():
    cut = "[ RUN      ] Late.Case\n...\n[This part of the test output was removed since it exceeds the threshold of 10 bytes.]\n"
    assert parsers.gtest_cases(cut) == []


def test_items_name_cases_by_preset_and_executable():
    items, entries, cases = parsers.test_items("p", parsers.parse_junit(JUNIT))
    by_name = {item["name"]: item for item in items}
    assert (entries, cases) == (6, 7)
    assert by_name["p:AlphaTests:AlphaTest.Works"] == {"name": "p:AlphaTests:AlphaTest.Works", "durationMs": 12, "result": "passed"}
    assert by_name["p:AlphaTests:BetaTest.Allocates"]["result"] == "skipped"
    assert by_name["p:AlphaTests:GammaTest.Breaks"]["result"] == "failed"
    assert by_name["p:AlphaTests:DeltaTest.Crashes"]["result"] == "failed"
    assert by_name["p:AlphaControlSmoke"] == {"name": "p:AlphaControlSmoke", "durationMs": 250, "result": "skipped"}
    assert by_name["p:AlphaScenario.Open"]["durationMs"] == 500
    assert "p:AlphaTests.Shard0" not in by_name


def test_a_shard_with_no_case_is_an_item_itself_and_a_failed_one_with_only_passed_cases_too():
    items, _, _ = parsers.test_items("p", parsers.parse_junit(JUNIT))
    assert {"name": "p:AlphaTests.Shard3", "durationMs": 100, "result": "passed"} in items
    quiet = [{"name": "Exe.Shard0", "seconds": 4.0, "status": "failed", "output": "[ RUN      ] A.B\n[       OK ] A.B (1 ms)\n"}]
    items, _, _ = parsers.test_items("p", quiet)
    assert [(i["name"], i["result"]) for i in items] == [("p:Exe:A.B", "passed"), ("p:Exe.Shard0", "failed")]


def test_a_timeout_a_crash_and_an_assertion_are_told_apart():
    assert parsers.failure_kind("Timeout", STOPPED_SHARD) == "timeout"
    for message in ("SEGFAULT", "Subprocess aborted", "Subprocess killed", "Bus error", "SIGTRAP", "Exit code 0xc0000409\n"):
        assert parsers.failure_kind(message, "") == "crash"
    assert parsers.failure_kind("Failed", FAILING_SHARD) == "failed"
    assert parsers.failure_kind("Failed", CRASHING_SHARD) == "crash"
    assert parsers.failure_kind("Failed", CRASHING_SHARD + parsers.OUTPUT_CUT_MARK) == "failed"


def test_a_shard_that_stopped_is_an_item_of_its_own_and_its_unstarted_cases_are_counted():
    entries = parsers.parse_junit(STOPPED_JUNIT)
    assert [e["message"] for e in entries] == ["Timeout", "SEGFAULT", "Subprocess aborted"]
    items, _, _ = parsers.test_items("p", entries)
    assert {"name": "p:AlphaTests.Shard0", "durationMs": 600000, "result": "failed"} in items
    assert {"name": "p:AlphaTests.Shard1", "durationMs": 1500, "result": "failed"} in items
    assert parsers.failure_summary(entries) == {"timeout": 1, "crash": 2, "notrun": 6}


def test_a_shard_with_a_failed_assertion_only_is_its_cases():
    entries = parsers.parse_junit(JUNIT)
    items, _, _ = parsers.test_items("p", entries)
    assert "p:AlphaTests.Shard1" not in [item["name"] for item in items]
    assert "p:AlphaTests.Shard2" in [item["name"] for item in items]
    assert parsers.failure_summary(entries) == {"timeout": 0, "crash": 1, "notrun": 0}
