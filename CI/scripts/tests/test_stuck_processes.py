"""stuck_processes.py: the parser on a fixed `ps` text and the filter by folder with a stub for the working folders."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import stuck_processes as stuck  # noqa: E402

PS_TEXT = """  PID  PPID STAT     ELAPSED COMMAND
    1     0 Ss   14-08:33:53 /sbin/launchd
 1516     1 UNE  01-21:30:28 bin/BagiEngineTests --gtest_filter=ModelAnimator*.AnInterrupted*
 7029     1 UE   02-04:34:17 /Users/dev/Documents/Develop/w2/build/macos-debug/bin/BagiSdlGpuTests
 7373     1 UNE     04:12:37 build/macos-debug/bin/DemoTests --gtest_filter=DemoStressScenesTest.*:DemoStressNoThreeDTest.*
 8001  120 S      00:03 /Users/dev/Documents/My Games/w1/build/bin/DemoTests --gtest_color=no
 8002     1 UE       00:45 /Users/dev/Documents/My Games/w1/build/bin/Match3Tests
 8003     1 U     12:00:01 /Users/dev/waiting-on-disk
 8004     1 E         01:02 /Users/dev/exiting-but-runnable
"""


def test_parse_takes_only_the_states_with_both_u_and_e():
    found = stuck.parse_ps(PS_TEXT)
    assert [item.pid for item in found] == [1516, 7029, 7373, 8002]
    assert [item.stat for item in found] == ["UNE", "UE", "UNE", "UE"]


def test_parse_keeps_the_whole_command_with_spaces_and_arguments():
    by_pid = {item.pid: item for item in stuck.parse_ps(PS_TEXT)}
    assert by_pid[8002].command == "/Users/dev/Documents/My Games/w1/build/bin/Match3Tests"
    assert by_pid[7373].command.endswith("--gtest_filter=DemoStressScenesTest.*:DemoStressNoThreeDTest.*")
    assert by_pid[7373].ppid == 1


@pytest.mark.parametrize("etime, seconds", [("00:03", 3), ("04:12:37", 4 * 3600 + 12 * 60 + 37),
                                            ("01-21:30:28", 86400 + 21 * 3600 + 30 * 60 + 28), ("14-08:33:53", 14 * 86400 + 8 * 3600 + 33 * 60 + 53)])
def test_age_of_reads_every_form_of_etime(etime, seconds):
    assert stuck.age_of(etime) == seconds


def test_parse_ignores_a_header_and_blank_lines_only_text():
    assert stuck.parse_ps("  PID  PPID STAT ELAPSED COMMAND\n\n") == []


def test_under_matches_an_absolute_command_with_spaces_and_asks_no_one_for_it():
    asked = []

    def folders(pids):
        asked.extend(pids)
        return {}

    found = stuck.filter_under(stuck.parse_ps(PS_TEXT), "/Users/dev/Documents/My Games/w1", folders)
    assert [item.pid for item in found] == [8002]
    assert 8002 not in asked


def test_under_uses_the_working_folder_for_a_relative_command():
    found = stuck.filter_under(stuck.parse_ps(PS_TEXT), "/Users/dev/w1",
                               lambda pids: {7373: "/Users/dev/w1/engine", 1516: "/Users/dev/w3/engine"})
    assert [item.pid for item in found] == [7373]


def test_under_does_not_match_a_sibling_folder_with_the_same_prefix():
    found = stuck.filter_under(stuck.parse_ps(PS_TEXT), "/Users/dev/Documents/Develop/w", lambda pids: {})
    assert found == []


def test_a_pid_lsof_does_not_answer_for_is_named_on_stderr(capsys):
    found = stuck.filter_under(stuck.parse_ps(PS_TEXT), "/Users/dev/w1", lambda pids: {7373: "/Users/dev/w1/engine"})
    assert [item.pid for item in found] == [7373]
    err = capsys.readouterr().err
    assert "1516" in err and "7373" not in err


def test_the_lines_print_pid_age_and_command():
    item = stuck.Stuck(7373, 1, "UNE", 4 * 3600 + 12 * 60 + 37, "build/bin/DemoTests")
    assert stuck.line_of(item) == "7373 04:12:37 build/bin/DemoTests"
    assert stuck.age_text(86400 + 61) == "1d 00:01:01"


def test_main_prints_a_count_and_exits_1_when_some_are_stuck(monkeypatch, capsys):
    monkeypatch.setattr(sys, "platform", "darwin")
    monkeypatch.setattr(stuck, "scan", lambda under: stuck.parse_ps(PS_TEXT))
    assert stuck.main([]) == stuck.EXIT_STUCK
    out = capsys.readouterr().out.splitlines()
    assert out[-1] == "4 stuck"
    assert out[0].startswith("1516 1d 21:30:28 ")


def test_main_exits_0_when_none_and_77_off_macos(monkeypatch, capsys):
    monkeypatch.setattr(sys, "platform", "darwin")
    monkeypatch.setattr(stuck, "scan", lambda under: [])
    assert stuck.main(["--json"]) == stuck.EXIT_NONE
    assert capsys.readouterr().out.strip() == "[]"
    monkeypatch.setattr(sys, "platform", "linux")
    assert stuck.main([]) == stuck.EXIT_NOT_MAC
