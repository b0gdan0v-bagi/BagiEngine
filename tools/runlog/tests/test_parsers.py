"""parsers.py over the text formats of ninja and ccache."""

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

import parsers  # noqa: E402

NOW_S = 1_800_000_000


def line(start, end, mtime, output, digest="h"):
    return f"{start}\t{end}\t{mtime}\t{output}\t{digest}"


def log(version, *lines):
    return "\n".join([f"# ninja log v{version}", *lines]) + "\n"


def test_v5_log_in_nanoseconds_drops_stale_entries_and_keeps_durations():
    text = log(
        5,
        line(0, 500, (NOW_S - 100) * 10**9, "old.o", "a"),
        line(10, 410, (NOW_S - 1) * 10**9, "new.o", "b"),
    )
    steps = parsers.parse_ninja_log(text, NOW_S)
    assert [(s.output, s.duration_ms) for s in steps] == [("new.o", 400)]


def test_v7_log_in_milliseconds_and_the_two_second_margin():
    text = log(
        7,
        line(0, 7, (NOW_S - 2) * 1000 + 1, "edge.o", "a"),
        line(0, 7, (NOW_S - 3) * 1000, "late.o", "b"),
    )
    assert [s.output for s in parsers.parse_ninja_log(text, NOW_S)] == ["edge.o"]


def test_an_unknown_header_or_an_empty_text_gives_nothing():
    assert parsers.parse_ninja_log(log(4, line(0, 1, NOW_S * 10**9, "a.o")), 0) == []
    assert parsers.parse_ninja_log(log(8, line(0, 1, NOW_S * 10**9, "a.o")), 0) == []
    assert parsers.parse_ninja_log("", 0) == []
    assert parsers.parse_ninja_log("garbage\n1\t2\t3\ta\th\n", 0) == []


def test_the_same_output_twice_keeps_the_later_line():
    text = log(7, line(0, 100, NOW_S * 10**9, "a.o", "x"), line(5, 905, NOW_S * 10**9, "a.o", "y"))
    steps = parsers.parse_ninja_log(text, NOW_S)
    assert [(s.output, s.duration_ms) for s in steps] == [("a.o", 900)]


def test_outputs_of_one_command_are_one_step():
    text = log(7, line(0, 900, NOW_S * 10**9, "build.ninja", "x"), line(0, 900, NOW_S * 10**9, "cmake_install.cmake", "x"))
    assert [s.output for s in parsers.parse_ninja_log(text, NOW_S)] == ["build.ninja"]


def test_malformed_lines_are_skipped():
    text = log(7, "short\tline", line("a", "b", "c", "x.o"), line(0, 3, NOW_S * 10**9, "ok.o"))
    assert [s.output for s in parsers.parse_ninja_log(text, 0)] == ["ok.o"]


def test_every_mtime_unit_reads_as_the_same_time():
    seconds = NOW_S
    # Windows ninja: a FILETIME (seconds since 1601, 11644473600 before the Unix epoch) minus 12622770400 s, in 100 ns.
    ticks = (seconds + 11644473600 - 12622770400) * 10**7
    for value in (seconds, seconds * 1000, ticks, seconds * 10**9):
        assert abs(parsers.mtime_seconds(value) - seconds) < 1


def steps_of(*pairs):
    return [parsers.Step(output, ms, 0.0) for output, ms in pairs]


def test_slowest_steps_split_compile_and_link_and_limit_each():
    steps = steps_of(("a.o", 5), ("b.obj", 9), ("c.pch", 1), ("lib/x.a", 3), ("bin/y", 7), ("bin/z", 2))
    got = parsers.slowest_steps(steps, 2, 1)
    assert got == [("b.obj", 9), ("a.o", 5), ("bin/y", 7)]


def test_paths_are_relative_to_the_build_folder_with_forward_slashes():
    build = Path("/w/build/p")
    steps = steps_of(("/w/build/p/src/a.cpp.o", 5), ("bin\\y.exe", 4), ("/elsewhere/g.h", 3))
    got = dict(parsers.slowest_steps(steps, 5, 5, build))
    assert set(got) == {"src/a.cpp.o", "bin/y.exe", "/elsewhere/g.h"}


def test_ccache_counts_add_both_kinds_of_hit():
    text = json.dumps({"direct_cache_hit": 7, "preprocessed_cache_hit": 2, "cache_miss": 4, "called_for_link": 9})
    assert parsers.ccache_counts(text) == (9, 4)


def test_ccache_counts_of_a_broken_text_is_none():
    assert parsers.ccache_counts("ccache: error: No stats log") is None
    assert parsers.ccache_counts("[1]") is None
    assert parsers.ccache_counts('{"direct_cache_hit": "x", "cache_miss": 1}') is None
    assert parsers.ccache_counts("{}") is None
