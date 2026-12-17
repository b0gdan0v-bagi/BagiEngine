"""The cleanup step of the model pipeline without a real Blender: where the program is found, how it is run and what a run answers
(artgen_blender.py), then what the service, the preset and the command line do around it with a stand-in program. The real script is
tested in test_artgen_blender.py."""

import json
import os
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_blender  # noqa: E402
import comfyui_check  # noqa: E402
from test_artgen_model import stand_in  # noqa: E402

CLEANED = b"cleaned bytes"
REPORT = {"ok": True, "triangles": {"before": 9000, "after": 800}, "joints": {"before": 3, "after": 3}}
# What the real script does with its arguments: it writes `--output` and prints one report line
CLEANS = (
    "args = sys.argv[1:]\n"
    "open(args[args.index('--output') + 1], 'wb').write(%r)\n"
    "print('noise before')\n"
    "print('ARTGEN_CLEAN ' + %r)\n"
) % (CLEANED, json.dumps(REPORT))


def blender_in(folder, body=CLEANS):
    return stand_in(folder, body)


@pytest.fixture
def places(tmp_path, monkeypatch):
    """No Blender anywhere: an empty PATH and no standard place; local.json is the suite's empty one."""
    monkeypatch.setenv("PATH", str(tmp_path / "nowhere"))
    monkeypatch.delenv("ProgramFiles", raising=False)
    monkeypatch.setattr(artgen_blender, "MAC_PROGRAM", str(tmp_path / "nowhere" / "Blender"))
    monkeypatch.setattr(artgen_blender, "LINUX_PROGRAMS", ())
    return tmp_path


def write_local(**settings):
    Path(comfyui_check.LOCAL_SETTINGS).write_text(json.dumps(settings), encoding="utf-8")


# --- find


def test_nothing_is_found_where_nothing_is(places):
    assert artgen_blender.find_blender() is None


def test_an_explicit_program_wins_over_everything_else(places):
    folder = places / "a"
    folder.mkdir()
    explicit, named = blender_in(folder), blender_in(places)
    write_local(**{artgen_blender.BLENDER_SETTING: str(named)})
    assert artgen_blender.find_blender(explicit) == str(explicit)


def test_local_json_comes_before_path_and_the_standard_places(places, monkeypatch):
    on_path, named = places / "bin", places / "named"
    on_path.mkdir(), named.mkdir()
    program = blender_in(on_path)
    program.rename(on_path / "blender")
    monkeypatch.setenv("PATH", str(on_path))
    standard = blender_in(places)
    monkeypatch.setattr(artgen_blender, "MAC_PROGRAM", str(standard))
    assert artgen_blender.find_blender() == str(on_path / "blender")
    write_local(**{artgen_blender.BLENDER_SETTING: str(blender_in(named))})
    assert artgen_blender.find_blender() == str(named / "engine")


def test_a_standard_place_is_the_last_resort(places, monkeypatch):
    standard = blender_in(places)
    monkeypatch.setattr(artgen_blender, "MAC_PROGRAM", str(standard))
    assert artgen_blender.find_blender() == str(standard)


@pytest.mark.skipif(os.name == "nt", reason="Windows has no executable bit")
def test_a_name_that_is_no_executable_file_falls_through(places, monkeypatch):
    standard = blender_in(places)
    monkeypatch.setattr(artgen_blender, "LINUX_PROGRAMS", (str(standard),))
    (places / "plain.txt").write_text("not a program", encoding="utf-8")
    (places / "plain.txt").chmod(0o644)
    write_local(**{artgen_blender.BLENDER_SETTING: str(places / "missing")})
    assert artgen_blender.find_blender(places / "plain.txt") == str(standard)


def test_the_newest_windows_install_is_taken_first(places, monkeypatch):
    for version in ("Blender 4.2", "Blender 4.10", "Blender 3.6"):
        (places / artgen_blender.WINDOWS_FOLDER / version).mkdir(parents=True)
    monkeypatch.setenv("ProgramFiles", str(places))
    names = [Path(place).parent.name for place in artgen_blender.standard_places() if place.endswith("blender.exe")]
    assert names == ["Blender 4.10", "Blender 4.2", "Blender 3.6"]


# --- run


def test_a_clean_run_answers_the_report_and_moves_the_file_to_the_target(tmp_path):
    source = tmp_path / "in.glb"
    source.write_bytes(b"raw")
    target = tmp_path / "out" / "cleaned.glb"
    answer = artgen_blender.clean_model(blender_in(tmp_path), source, target)
    assert answer == {"ok": True, "report": REPORT}
    assert target.read_bytes() == CLEANED
    assert [path.name for path in target.parent.iterdir()] == ["cleaned.glb"]


def test_the_command_line_the_script_gets(tmp_path):
    record = tmp_path / "args.json"
    body = f"import json\nargs = sys.argv[1:]\njson.dump(args, open({str(record)!r}, 'w'))\n" + CLEANS
    source, target, settings = tmp_path / "in.glb", tmp_path / "out.glb", tmp_path / "settings.json"
    program = blender_in(tmp_path, body)
    assert artgen_blender.clean_model(program, source, target, triangles=500, settings=settings)["ok"]
    args = json.loads(record.read_text(encoding="utf-8"))
    assert args[:5] == ["--background", "--factory-startup", "--python-exit-code", "1", "--python"]
    assert args[5] == str(artgen_blender.SCRIPT) and Path(artgen_blender.SCRIPT).is_file()
    rest = args[6:]
    assert rest[0] == "--" and rest[rest.index("--input") + 1] == str(source.resolve())
    assert rest[rest.index("--triangles") + 1] == "500" and rest[rest.index("--settings") + 1] == str(settings.resolve())
    output = Path(rest[rest.index("--output") + 1])
    assert output != target and output.parent == target.resolve().parent


def test_without_a_budget_or_settings_the_script_is_not_told_one(tmp_path):
    record = tmp_path / "args.json"
    body = f"import json\njson.dump(sys.argv, open({str(record)!r}, 'w'))\n" + CLEANS
    artgen_blender.clean_model(blender_in(tmp_path, body), tmp_path / "in.glb", tmp_path / "out.glb")
    args = json.loads(record.read_text(encoding="utf-8"))
    assert "--triangles" not in args and "--settings" not in args


def test_a_report_of_a_failure_is_the_answer(tmp_path):
    body = "print('ARTGEN_CLEAN {\"ok\": false, \"error\": \"the file is empty\"}'); sys.exit(1)"
    answer = artgen_blender.clean_model(blender_in(tmp_path, body), tmp_path / "in.glb", tmp_path / "out.glb")
    assert answer == {"ok": False, "error": "the file is empty"}


def test_an_exit_without_a_report_says_the_code_and_the_tail_of_stderr(tmp_path):
    body = "sys.stderr.write('Traceback ... ' + 'x' * 1000 + 'the end'); sys.exit(3)"
    answer = artgen_blender.clean_model(blender_in(tmp_path, body), tmp_path / "in.glb", tmp_path / "out.glb")
    assert answer["ok"] is False and "exited with 3" in answer["error"] and answer["error"].endswith("the end")
    assert len(answer["error"]) < 500


def test_an_exit_of_zero_without_a_report_is_a_failure(tmp_path):
    answer = artgen_blender.clean_model(blender_in(tmp_path, "print('hello')"), tmp_path / "in.glb", tmp_path / "out.glb")
    assert answer == {"ok": False, "error": f"{tmp_path / 'engine'} printed no cleanup report"}


def test_a_report_without_its_file_is_a_failure(tmp_path):
    body = "print('ARTGEN_CLEAN {\"ok\": true}')"
    answer = artgen_blender.clean_model(blender_in(tmp_path, body), tmp_path / "in.glb", tmp_path / "out.glb")
    assert answer["ok"] is False and "wrote no file" in answer["error"]


def test_a_stale_target_is_never_taken_for_the_result(tmp_path):
    target = tmp_path / "out.glb"
    target.write_bytes(b"from an earlier run")
    body = "print('ARTGEN_CLEAN {\"ok\": true}')"
    assert artgen_blender.clean_model(blender_in(tmp_path, body), tmp_path / "in.glb", target)["ok"] is False


def test_a_failed_run_leaves_no_half_file(tmp_path):
    body = "args = sys.argv[1:]\nopen(args[args.index('--output') + 1], 'wb').write(b'half')\nsys.exit(1)"
    folder = tmp_path / "out"
    answer = artgen_blender.clean_model(blender_in(tmp_path, body), tmp_path / "in.glb", folder / "out.glb")
    assert answer["ok"] is False and list(folder.iterdir()) == []


def test_a_program_that_hangs_is_given_up_on_after_the_time_limit(tmp_path):
    body = "import time\ntime.sleep(60)"
    answer = artgen_blender.clean_model(blender_in(tmp_path, body), tmp_path / "in.glb", tmp_path / "out.glb", timeout=0.5)
    assert answer["ok"] is False and "did not finish the cleanup in 0.5 s" in answer["error"]


def test_a_program_that_cannot_be_run_is_a_sentence(tmp_path):
    answer = artgen_blender.clean_model(tmp_path / "missing", tmp_path / "in.glb", tmp_path / "out.glb")
    assert answer["ok"] is False and "cannot be run" in answer["error"]
