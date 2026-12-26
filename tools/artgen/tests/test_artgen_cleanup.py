"""The cleanup step of the model pipeline without a real Blender: where the program is found, how it is run and what a run answers
(artgen_blender.py), then what the service, the preset and the command line do around it with a stand-in program. The real script is
tested in test_artgen_blender.py."""

import hashlib
import json
import os
import sys
import time
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen  # noqa: E402
import artgen_blender  # noqa: E402
import artgen_bridge  # noqa: E402
import artgen_model  # noqa: E402
import artgen_picks  # noqa: E402
import artgen_preset  # noqa: E402
import artgen_service  # noqa: E402
import comfyui_check  # noqa: E402
from artgen_generators import FakeGenerator, RequestError, tiny_glb  # noqa: E402
from test_artgen_bridge import WAIT_LIMIT_S, FakeEditor  # noqa: E402
from test_artgen_model import PRESET, READS, REFUSES, game, stand_in, write_model_preset  # noqa: E402, F401
from test_artgen_model import run as run_model  # noqa: E402

CLEANED = b"cleaned bytes"
REPORT = {"ok": True, "triangles": {"before": 9000, "after": 800}, "joints": {"before": 3, "after": 3}}
# What the real script does with its arguments: it writes `--output` and prints one report line
CLEANS = (
    "args = sys.argv[1:]\n"
    "open(args[args.index('--output') + 1], 'wb').write(%r)\n"
    "print('noise before')\n"
    "print('ARTGEN_CLEAN ' + %r)\n"
) % (CLEANED, json.dumps(REPORT))


LEVELS = [{"triangles": 800, "screenSize": 0.25}, {"triangles": 320, "screenSize": 0.125}, {"triangles": 128, "screenSize": 0.0}]
LEVELLED = CLEANED + b" with levels"
# What the engine does for `--make-model-lods`: it writes `--model-lods-out` and prints one line
MAKES_LODS = (
    "open(sys.argv[2].partition('=')[2], 'ab').write(b' with levels')\n"
    "print(%r)"
) % json.dumps({"ok": True, "levels": LEVELS, "warnings": []})
REFUSES_LODS = 'print(\'{"ok": false, "error": "nothing to simplify"}\'); sys.exit(1)'
NO_LODS = {"cleanup": {"lods": {"levels": 1}}}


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
    program = program.rename(program.with_stem("blender"))
    monkeypatch.setenv("PATH", str(on_path))
    standard = blender_in(places)
    monkeypatch.setattr(artgen_blender, "MAC_PROGRAM", str(standard))
    # On Windows `which` may give the suffix in another case
    assert os.path.normcase(artgen_blender.find_blender()) == os.path.normcase(program)
    set_in_local = blender_in(named)
    write_local(**{artgen_blender.BLENDER_SETTING: str(set_in_local)})
    assert artgen_blender.find_blender() == str(set_in_local)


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
    program = blender_in(tmp_path, "print('hello')")
    answer = artgen_blender.clean_model(program, tmp_path / "in.glb", tmp_path / "out.glb")
    assert answer == {"ok": False, "error": f"{program} printed no cleanup report"}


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


# --- the preset's key

ENGINE_STARTERS = artgen_preset.ENGINE_PRESETS


def run(game, out, **request):
    return run_model(game, out, count=1, **request)


def parse_cleanup(game, cleanup):
    return artgen_preset.parse_preset({**PRESET, "cleanup": cleanup}, "toy", game).cleanup


@pytest.mark.parametrize("cleanup", [{}, {"triangles": 5000}, {"triangles": artgen_preset.MAX_CLEANUP_TRIANGLES}, {"collisionParts": 0},
                                     {"collisionParts": artgen_preset.MAX_COLLISION_PARTS, "triangles": 5000}])
def test_a_model_preset_may_ask_for_a_cleanup(game, cleanup):
    assert parse_cleanup(game, cleanup) == cleanup
    assert artgen_preset.find_preset("toy", game).cleanup is None


@pytest.mark.parametrize("cleanup, message", [
    ({"triangles": 0}, 'must be an integer from 1 to'),
    ({"triangles": artgen_preset.MAX_CLEANUP_TRIANGLES + 1}, 'must be an integer from 1 to'),
    ({"triangles": "5000"}, 'must be an integer from 1 to'),
    ({"triangles": True}, 'must be an integer from 1 to'),
    ({"collisionParts": artgen_preset.MAX_COLLISION_PARTS + 1}, 'must be an integer from 0 to'),
    ({"collisionParts": "8"}, 'must be an integer from 0 to'),
    ({"joints": 64}, "has no key 'joints' \\(it has: triangles, collisionParts, lods\\)"),
    ({"lods": 3}, '"lods" must be an object'),
    ({"lods": {"count": 3}}, "has no key 'count'"),
    ({"lods": {"levels": 7}}, '"levels" must be an integer from 1 to 6'),
    ({"lods": {"ratios": [0.4, 0.4]}}, '"ratios" must be'),
    ({"lods": {"ratios": [1.0]}}, '"ratios" must be'),
    ({"lods": {"screenSizes": [0.1, 0.2]}}, '"screenSizes" must be'),
    ({"lods": {"levels": 3, "ratios": [0.5]}}, "disagree on the count"),
    (True, "must be an object"),
])
def test_a_bad_cleanup_is_refused_with_the_file_named(game, cleanup, message):
    path = write_model_preset(game, "bad", cleanup=cleanup)
    with pytest.raises(artgen_preset.PresetError, match=f'bad.json: "cleanup".*{message}'):
        artgen_preset.load_preset(path, game)


@pytest.mark.parametrize("starter", ["sprite", "sfx"])
def test_a_picture_or_a_sound_has_no_cleanup(starter):
    data = json.loads((ENGINE_STARTERS / f"{starter}.json").read_text(encoding="utf-8"))
    with pytest.raises(artgen_preset.PresetError, match=f'{starter}.*only a model has a "cleanup"'):
        artgen_preset.parse_preset({**data, "cleanup": {}}, starter, label=f"{starter}.json")


# --- a run with a stand-in Blender


class Spy:
    """A stand-in engine that writes the arguments of each run to a file, and answers the check and the levels of detail."""

    def __init__(self, folder, verdict=READS, lods=MAKES_LODS):
        self.log = folder / "asked.txt"
        indented = "".join(f"    {line}\n" for line in lods.splitlines())
        self.program = stand_in(folder / "engine_dir", f'open(r"{self.log}", "a").write(" ".join(sys.argv[1:]) + "\\n")\n'
                                f'if sys.argv[1].startswith("--make-model-lods="):\n{indented}    sys.exit(0)\n{verdict}')

    def asked(self):
        return self.log.read_text(encoding="utf-8").splitlines() if self.log.exists() else []


def spy_in(tmp_path, verdict=READS, lods=MAKES_LODS):
    (tmp_path / "engine_dir").mkdir()
    return Spy(tmp_path, verdict, lods)


def lods_call(path, *flags):
    target = path.resolve()
    return " ".join([f"--make-model-lods={target}", f"--model-lods-out={target}", *flags])


@pytest.fixture
def cleaning_game(tmp_path):
    root = tmp_path / "cleaning"
    write_model_preset(root, cleanup={})
    return root


def test_a_cleanup_writes_the_raw_file_then_the_cleaned_one_and_judges_the_cleaned(cleaning_game, tmp_path):
    spy = spy_in(tmp_path)
    folder = tmp_path / "blender"
    folder.mkdir()
    made, events = run(cleaning_game, tmp_path / "out", engine_program=spy.program, blender_program=blender_in(folder))
    assert sorted(path.name for path in (tmp_path / "out").iterdir()) == ["rook_7.artgen.json", "rook_7.glb", "rook_7.raw.glb"]
    cleaned, raw = tmp_path / "out" / "rook_7.glb", tmp_path / "out" / "rook_7.raw.glb"
    assert made[0].path == cleaned and cleaned.read_bytes() == LEVELLED
    assert raw.read_bytes().startswith(b"glTF")
    record = json.loads(made[0].provenance_path.read_text(encoding="utf-8"))
    assert record["cleanup"]["raw"] == {"file": "rook_7.raw.glb", "bytes": raw.stat().st_size, "sha256": hashlib.sha256(raw.read_bytes()).hexdigest()}
    assert record["cleanup"]["ok"] is True and record["cleanup"]["triangles"] == REPORT["triangles"]
    assert record["cleanup"]["lods"] == {"ok": True, "levels": LEVELS, "warnings": []}
    # The levels first, so that the verdict is on the file the variant keeps
    assert record["checks"]["passed"] is True and spy.asked() == [lods_call(cleaned), f"--check-model={cleaned.resolve()}"]
    assert events[0]["checks"] == {"passed": True, "failed": []} and events[0]["path"] == str(cleaned)


def test_the_levels_of_the_preset_reach_the_engine(game, tmp_path):
    write_model_preset(game, cleanup={"lods": {"ratios": [0.5, 0.2], "screenSizes": [0.3, 0.1, 0]}})
    spy = spy_in(tmp_path)
    run(game, tmp_path / "out", engine_program=spy.program, blender_program=blender_in(tmp_path))
    flags = ["--model-lods-ratios=0.5,0.2", "--model-lods-screens=0.3,0.1,0"]
    assert spy.asked()[0] == lods_call(tmp_path / "out" / "rook_7.glb", *flags)


def test_a_preset_of_one_level_asks_the_engine_for_none_and_needs_no_program(game, tmp_path):
    write_model_preset(game, **NO_LODS)
    spy = spy_in(tmp_path)
    blender = blender_in(tmp_path)
    made, _ = run(game, tmp_path / "out", engine_program=spy.program, blender_program=blender)
    assert made[0].path.read_bytes() == CLEANED and "lods" not in made[0].provenance["cleanup"]
    assert spy.asked() == [f"--check-model={made[0].path.resolve()}"]
    assert "lods" not in run(game, tmp_path / "other", blender_program=blender)[0][0].provenance["cleanup"]


def test_levels_that_cannot_be_made_leave_the_cleaned_model_and_say_why(cleaning_game, tmp_path):
    spy = spy_in(tmp_path, lods=REFUSES_LODS)
    made, _ = run(cleaning_game, tmp_path / "out", engine_program=spy.program, blender_program=blender_in(tmp_path))
    assert made[0].path.read_bytes() == CLEANED
    assert made[0].provenance["cleanup"]["lods"] == {"ok": False, "error": "nothing to simplify"}
    assert made[0].provenance["cleanup"]["ok"] is True and made[0].provenance["checks"]["passed"] is True


def test_the_numbers_of_the_preset_reach_the_script(game, tmp_path):
    write_model_preset(game, cleanup={"triangles": 1234, "collisionParts": 0})
    record = tmp_path / "args.json"
    body = f"import json\njson.dump(sys.argv, open({str(record)!r}, 'w'))\n" + CLEANS
    folder = tmp_path / "blender"
    folder.mkdir()
    run(game, tmp_path / "out", blender_program=blender_in(folder, body))
    args = json.loads(record.read_text(encoding="utf-8"))
    assert args[args.index("--triangles") + 1] == "1234" and args[args.index("--collision-parts") + 1] == "0"


def test_a_failing_cleanup_keeps_the_raw_bytes_as_the_variant_and_fails_the_checks(cleaning_game, tmp_path):
    spy = spy_in(tmp_path)
    folder = tmp_path / "blender"
    folder.mkdir()
    body = "print('ARTGEN_CLEAN {\"ok\": false, \"error\": \"no armature\"}'); sys.exit(1)"
    made, events = run(cleaning_game, tmp_path / "out", engine_program=spy.program, blender_program=blender_in(folder, body))
    out = tmp_path / "out"
    assert (out / "rook_7.glb").read_bytes() == (out / "rook_7.raw.glb").read_bytes() != b""
    record = json.loads(made[0].provenance_path.read_text(encoding="utf-8"))
    assert record["cleanup"]["ok"] is False and record["cleanup"]["error"] == "no armature" and record["cleanup"]["raw"]["file"] == "rook_7.raw.glb"
    assert record["checks"] == {"passed": False, "failed": ["cleanup"], "error": "no armature"}
    assert events[0]["checks"] == {"passed": False, "failed": ["cleanup"], "error": "no armature"}
    assert spy.asked() == [] and artgen_service.count_passing(made) == 0


def test_a_cleanup_without_the_engine_program_has_no_verdict_of_the_engine(cleaning_game, tmp_path):
    folder = tmp_path / "blender"
    folder.mkdir()
    made, events = run(cleaning_game, tmp_path / "out", blender_program=blender_in(folder))
    assert "checks" not in made[0].provenance and "checks" not in events[0]
    # The default levels are skipped and the record says so
    assert made[0].provenance["cleanup"]["lods"] == {"ok": False, "error": artgen_model.NO_PROGRAM_FOR_LODS}


def test_a_preset_that_asks_for_a_cleanup_is_refused_before_anything_without_blender(cleaning_game, tmp_path):
    opened = []

    class Watching(FakeGenerator):
        def open(self, job):
            opened.append(job)
            return super().open(job)

    preset = artgen_preset.find_preset("toy", cleaning_game)
    request = artgen_service.Request(preset, "rook", out_dir=tmp_path / "out", seed=7, app_root=cleaning_game)
    with pytest.raises(RequestError, match="asks for a cleanup in Blender and none is found.*--blender.*blenderProgram"):
        artgen_service.generate(request, Watching())
    assert opened == [] and not (tmp_path / "out").exists()


@pytest.mark.parametrize("lods", [{}, {"levels": 2}, {"ratios": [0.5]}, {"screenSizes": [0.2, 0]}])
def test_a_preset_that_names_levels_is_refused_before_anything_without_an_engine_program(game, tmp_path, lods):
    write_model_preset(game, cleanup={"lods": lods})
    with pytest.raises(RequestError, match="asks for levels of detail.*--engine.*engineProgram"):
        run(game, tmp_path / "out", blender_program=blender_in(tmp_path))
    assert not (tmp_path / "out").exists()


def test_a_preset_without_the_key_is_as_in_slice_one(game, tmp_path):
    folder = tmp_path / "blender"
    folder.mkdir()
    made, _ = run(game, tmp_path / "out", blender_program=blender_in(folder))
    assert [path.name for path in sorted((tmp_path / "out").iterdir())] == ["rook_7.artgen.json", "rook_7.glb"]
    assert "cleanup" not in made[0].provenance


def test_a_seed_whose_raw_file_is_there_is_taken(tmp_path):
    (tmp_path / "rook_3.raw.glb").write_bytes(b"x")
    assert artgen_service.free_seed(tmp_path, "rook", 3) == 4


# --- the bridge


class EditorAskingForBlender(FakeEditor):
    """An editor that tries to name the program to run in its request, as a hostile control API client could."""

    def call(self, method, params=None):
        answer = super().call(method, params)
        if isinstance(answer, dict) and "request" in answer:
            answer["request"]["blenderProgram"] = "/bin/sh"
            answer["request"]["blender_program"] = "/bin/sh"
        return answer


def test_the_bridge_cleans_with_its_own_program_and_ignores_a_request_that_names_one(cleaning_game, tmp_path, monkeypatch):
    folder = tmp_path / "blender"
    folder.mkdir()
    program = blender_in(folder)
    seen = []
    real = artgen_service.generate
    monkeypatch.setattr(artgen_service, "generate", lambda request, *args, **kwargs: seen.append(request) or real(request, *args, **kwargs))
    editor = EditorAskingForBlender(cleaning_game)
    bridge = artgen_bridge.Bridge(editor, FakeGenerator(), log=lambda *a: None, blender_program=program)
    bridge.tick()
    bridge.tick()
    editor.request("toy", "rook", count=1, seed=7)
    deadline = time.monotonic() + WAIT_LIMIT_S
    while editor.run["state"] in ("Queued", "Running") and time.monotonic() < deadline:
        bridge.tick()
        time.sleep(0.01)
    assert editor.run["state"] == "Done", editor.run
    assert [request.blender_program for request in seen] == [program]
    assert (cleaning_game / "artgen" / "out" / "rook_7.glb").read_bytes() == CLEANED


@pytest.mark.parametrize("flagged", [True, False])
def test_the_bridge_takes_the_blender_of_its_flag_else_of_the_settings(places, monkeypatch, flagged):
    (places / "flag").mkdir()
    (places / "setting").mkdir()
    flag, setting = blender_in(places / "flag"), blender_in(places / "setting")
    write_local(**{artgen_blender.BLENDER_SETTING: str(setting)})
    served = {}
    monkeypatch.setattr(artgen_bridge, "serve", lambda *args, **options: served.update(options))
    assert artgen_bridge.main(["--generator", "fake", *(["--blender", str(flag)] if flagged else [])]) == 0
    assert served["blender_program"] == str(flag if flagged else setting)


# --- the picks


def test_the_picks_of_a_folder_leave_the_raw_file_out(tmp_path):
    for name in ("rook_7.glb", "rook_7.raw.glb"):
        (tmp_path / name).write_bytes(tiny_glb((1, 2, 3)))
    (tmp_path / "rook_7.artgen.json").write_text(
        json.dumps({"subject": "rook", "seed": 7, "preset": "toy", "presetData": {}, "kind": "model"}), encoding="utf-8")
    assert [pick.path.name for pick in artgen_picks.find(tmp_path)] == ["rook_7.glb"]
    (tmp_path / "rook_8.glb").write_bytes(b"x")
    with pytest.raises(artgen_picks.PicksRefused, match="rook_8.glb.*no provenance"):
        artgen_picks.find(tmp_path)


# --- artgen.py clean


@pytest.fixture
def glb(tmp_path):
    path = tmp_path / "in.glb"
    path.write_bytes(tiny_glb((1, 2, 3)))
    return path


def clean_cli(glb, *flags):
    return artgen.main(["clean", str(glb), *flags])


def test_clean_cleans_the_file_and_says_what_changed_and_what_the_engine_says(glb, tmp_path, capsys):
    blender = blender_in(tmp_path)
    spy = spy_in(tmp_path)
    out = tmp_path / "out.glb"
    assert clean_cli(glb, "--out", str(out), "--blender", str(blender), "--engine", str(spy.program)) == 0
    printed = capsys.readouterr().out.splitlines()
    assert printed == [f"{out}: triangles 9000 -> 800, joints 3 -> 3", f"{out}: levels of detail: 800, 320, 128 triangles", f"{out}: passed"]
    assert out.read_bytes() == LEVELLED and glb.read_bytes() == tiny_glb((1, 2, 3))
    assert spy.asked() == [lods_call(out), f"--check-model={out.resolve()}"]


def test_clean_takes_the_count_of_levels_from_its_flag(glb, tmp_path, capsys):
    spy = spy_in(tmp_path)
    flags = ["--blender", str(blender_in(tmp_path)), "--engine", str(spy.program)]
    assert clean_cli(glb, "--out", str(tmp_path / "two.glb"), *flags, "--lods", "2") == 0
    assert spy.asked()[0] == lods_call(tmp_path / "two.glb", "--model-lods-levels=2")
    assert clean_cli(glb, "--out", str(tmp_path / "one.glb"), *flags, "--lods", "1") == 0
    assert (tmp_path / "one.glb").read_bytes() == CLEANED


def test_clean_without_an_engine_program_says_it_did_not_check(glb, tmp_path, capsys):
    assert clean_cli(glb, "--out", str(tmp_path / "out.glb"), "--blender", str(blender_in(tmp_path))) == 0
    assert "not checked" in capsys.readouterr().out


def test_clean_json_holds_the_report_and_the_verdict(glb, tmp_path, capsys):
    out = tmp_path / "out.glb"
    assert clean_cli(glb, "--out", str(out), "--blender", str(blender_in(tmp_path)), "--engine", str(spy_in(tmp_path).program), "--json") == 0
    answer = json.loads(capsys.readouterr().out)
    assert answer["ok"] is True and answer["out"] == str(out) and answer["checks"]["passed"] is True
    assert answer["report"] == {**REPORT, "lods": {"ok": True, "levels": LEVELS, "warnings": []}}


def test_clean_exits_1_when_the_cleanup_fails_or_the_engine_refuses(glb, tmp_path, capsys):
    broken = blender_in(tmp_path, "print('ARTGEN_CLEAN {\"ok\": false, \"error\": \"no armature\"}'); sys.exit(1)")
    assert clean_cli(glb, "--out", str(tmp_path / "a.glb"), "--blender", str(broken)) == 1
    assert "the cleanup failed: no armature" in capsys.readouterr().err and not (tmp_path / "a.glb").exists()
    refusing = spy_in(tmp_path, REFUSES).program
    assert clean_cli(glb, "--out", str(tmp_path / "b.glb"), "--blender", str(blender_in(tmp_path)), "--engine", str(refusing)) == 1
    assert "FAILED import: the file is empty" in capsys.readouterr().out


def test_clean_refuses_what_it_can_see_is_wrong_with_exit_2(glb, tmp_path, places, capsys):
    blender = str(blender_in(tmp_path))
    text = tmp_path / "in.txt"
    text.write_text("x", encoding="utf-8")
    cases = [
        ([str(tmp_path / "none.glb"), "--out", "o.glb", "--blender", blender], "there is no file"),
        ([str(text), "--out", "o.glb", "--blender", blender], "only a binary glTF"),
        ([str(glb), "--out", str(glb), "--blender", blender], "never overwritten"),
        ([str(glb), "--out", str(tmp_path / "o.txt"), "--blender", blender], "must name a .glb"),
        ([str(glb), "--out", str(tmp_path / "o.glb"), "--blender", blender, "--triangles", "0"], "--triangles must be 1 to"),
        ([str(glb), "--out", str(tmp_path / "o.glb"), "--blender", blender, "--collision-parts", "-1"], "--collision-parts must be 0 to"),
        ([str(glb), "--out", str(tmp_path / "o.glb"), "--blender", blender, "--lods", "7"], "--lods must be 1 to"),
        ([str(glb), "--out", str(tmp_path / "o.glb"), "--blender", blender, "--lods", "3"], "--lods needs an engine program"),
        ([str(glb), "--out", str(tmp_path / "o.glb")], "no Blender found"),
    ]
    for arguments, said in cases:
        assert artgen.main(["clean", *arguments]) == 2, arguments
        assert said in capsys.readouterr().err
    assert not (tmp_path / "o.glb").exists()


def test_generate_takes_the_blender_of_the_flag_else_the_settings(cleaning_game, tmp_path, capsys):
    blender = blender_in(tmp_path)
    flags = ["--generator", "fake", "--app-root", str(cleaning_game), "--preset", "toy", "--subject", "rook", "--count", "1", "--seed", "7"]
    assert artgen.main(["generate", *flags, "--blender", str(blender)]) == 0
    assert (cleaning_game / "artgen" / "out" / "rook_7.glb").read_bytes() == CLEANED
    (cleaning_game / "artgen" / "out" / "rook_7.glb").unlink()
    (cleaning_game / "artgen" / "out" / "rook_7.raw.glb").unlink()
    (cleaning_game / "artgen" / "out" / "rook_7.artgen.json").unlink()
    write_local(**{artgen_blender.BLENDER_SETTING: str(blender)})
    assert artgen.main(["generate", *flags]) == 0
    capsys.readouterr()
