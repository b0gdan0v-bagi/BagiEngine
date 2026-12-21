"""The kind `model`: its presets, a run over the fake generator, the engine's verdict in the provenance and on the command line, the
bridge and the picks of a CI run."""

import json
import os
import re
import struct
import sys
import time
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen  # noqa: E402
import artgen_blender  # noqa: E402
import artgen_bridge  # noqa: E402
import artgen_ci_models  # noqa: E402
import artgen_comfyui  # noqa: E402
import artgen_import  # noqa: E402
import artgen_model  # noqa: E402
import artgen_picks  # noqa: E402
import artgen_preset  # noqa: E402
import artgen_service  # noqa: E402
import ci_generate  # noqa: E402
import comfyui_check  # noqa: E402
import fake_blender  # noqa: E402
from artgen_generators import FakeGenerator, GeneratorState, GeneratorStatus, RequestError, tiny_glb  # noqa: E402
from test_artgen_bridge import WAIT_LIMIT_S, FakeEditor  # noqa: E402
from test_artgen_headless import debug_stress_executable  # noqa: E402
from test_artgen_import import ImportEditor  # noqa: E402

WORKFLOW = "model_test"
PRESET = {"preset": 1, "title": "Toy models", "workflow": WORKFLOW, "prompt": "a {subject}, toy"}
GRAPH = {
    "1": {"class_type": "ModelPrompt", "inputs": {"text": "", "seed": 0}},
    "2": {"class_type": "SaveModel", "inputs": {"filename_prefix": ""}},
}
INPUTS = {"kind": "model", "prompt": ["1", "text"], "seed": ["1", "seed"], "output": "2"}


def write_model_preset(root, name="toy", **change):
    """A game's preset of kind `model` with the workflow it names."""
    workflows = root / "artgen" / "workflows"
    workflows.mkdir(parents=True, exist_ok=True)
    (workflows / f"{WORKFLOW}.json").write_text(json.dumps(GRAPH), encoding="utf-8")
    (workflows / f"{WORKFLOW}.inputs.json").write_text(json.dumps(INPUTS), encoding="utf-8")
    presets = root / "artgen" / "presets"
    presets.mkdir(parents=True, exist_ok=True)
    path = presets / f"{name}.json"
    path.write_text(json.dumps({**PRESET, **change}), encoding="utf-8")
    return path


def stand_in(folder, body):
    """A program that stands for the engine: `body` is Python that reads `sys.argv` and answers."""
    script = folder / "engine.py"
    script.write_text(f"import sys\n{body}\n", encoding="utf-8")
    if os.name == "nt":
        program = folder / "engine.bat"
        program.write_text(f'@"{sys.executable}" "{script}" %*\n', encoding="utf-8")
    else:
        program = folder / "engine"
        program.write_text(f'#!/bin/sh\nexec "{sys.executable}" "{script}" "$@"\n', encoding="utf-8")
        program.chmod(0o755)
    return program


READS = 'print(\'{"ok": true, "triangles": 4, "warnings": []}\')'
REFUSES = 'print(\'{"ok": false, "error": "the file is empty"}\'); sys.exit(1)'


@pytest.fixture
def game(tmp_path):
    root = tmp_path / "game"
    write_model_preset(root)
    return root


def run(game, out, **request):
    preset = artgen_preset.find_preset("toy", game)
    events = []
    made = artgen_service.generate(
        artgen_service.Request(preset, "rook", out_dir=out, seed=7, game_root=game, **request), FakeGenerator(), events.append)
    return made, [event for event in events if event["kind"] == "image"]


def glb_chunks(data):
    magic, version, length = struct.unpack_from("<III", data)
    assert (magic, version, length) == (0x46546C67, 2, len(data))
    chunks, at = [], 12
    while at < length:
        size, kind = struct.unpack_from("<II", data, at)
        chunks.append((kind, data[at + 8:at + 8 + size]))
        at += 8 + size
    return chunks


# --- presets


def test_a_preset_of_a_model_workflow_is_a_model(game):
    preset = artgen_preset.find_preset("toy", game)
    assert preset.kind == "model" and preset.workflow.name == WORKFLOW
    assert preset.checks is None and preset.duration is None


@pytest.mark.parametrize("key, value", [
    ("size", [64, 64]), ("checks", False), ("regenerate", {"extra": 1}), ("reference", {"mode": "init", "image": "a.png"}),
    ("accept", {"trim": True}), ("atlas", "toys"),
])
def test_a_model_preset_refuses_what_only_a_picture_has(game, key, value):
    path = write_model_preset(game, "bad", **{key: value})
    with pytest.raises(artgen_preset.PresetError, match=f'bad.json.*a model has no "{key}"'):
        artgen_preset.load_preset(path, game)


@pytest.mark.parametrize("change, message", [
    ({"kind": "image"}, "an image preset cannot use the workflow 'model_test', which makes model"),
    ({"provider": "gemini", "workflow": None}, "makes no model"),
])
def test_the_kind_must_fit_the_workflow_and_the_provider(game, change, message):
    data = {key: value for key, value in {**PRESET, "kind": "model", **change}.items() if value is not None}
    with pytest.raises(artgen_preset.PresetError, match=message):
        artgen_preset.parse_preset(data, "bad", game)


@pytest.mark.parametrize("request_keys, message", [
    ({"extra": 2}, "a model is not made again"),
    ({"reference": {"mode": "init", "image": "a.png"}}, "makes a model, which has no reference"),
])
def test_a_request_cannot_ask_a_model_for_what_only_a_picture_has(game, tmp_path, request_keys, message):
    with pytest.raises((RequestError, artgen_preset.PresetError), match=message):
        run(game, tmp_path / "out", **request_keys)
    assert not (tmp_path / "out").exists()


def test_comfyui_without_a_model_kind_names_the_install_flag(game):
    preset = artgen_preset.find_preset("toy", game)
    session = artgen_comfyui.ComfyUIGenerator("http://127.0.0.1:1").open(artgen_service.job_of(preset, "rook"))
    with pytest.raises(RequestError, match="makes no model") as refusal:
        session.start(GeneratorStatus(GeneratorState.READY, "", {"kinds": ["image", "audio"]}))
    assert "install --model" in str(refusal.value)


# --- the fake run


def test_the_fake_writes_a_glb_per_seed_with_its_provenance(game, tmp_path):
    made, events = run(game, tmp_path / "out", count=2)
    assert [result.path.name for result in made] == ["rook_7.glb", "rook_8.glb"]
    assert [event["output"] for event in events] == ["model", "model"]
    record = json.loads(made[0].provenance_path.read_text(encoding="utf-8"))
    assert record["kind"] == "model" and record["size"] is None and record["generatorFile"] == "fake_7.glb"
    assert "checks" not in record and "checks" not in events[0]
    first, second = (result.path.read_bytes() for result in made)
    assert [kind for kind, _ in glb_chunks(first)] == [0x4E4F534A, 0x004E4942]
    colours = [json.loads(glb_chunks(data)[0][1])["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"] for data in (first, second)]
    assert colours[0] != colours[1]


def test_a_seed_with_a_glb_is_taken(tmp_path):
    (tmp_path / "rook_3.glb").write_bytes(b"x")
    assert artgen_service.free_seed(tmp_path, "rook", 3) == 4


# --- the verdict


def test_the_program_gets_the_flag_with_the_absolute_path(tmp_path, monkeypatch):
    program = stand_in(tmp_path, f'open(r"{tmp_path / "argv"}", "w").write(sys.argv[1])\n{READS}')
    monkeypatch.chdir(tmp_path)
    verdict = artgen_model.check_model(program, "a b.glb")
    assert verdict == {"passed": True, "failed": [], "metrics": {"triangles": 4, "warnings": []}}
    assert (tmp_path / "argv").read_text() == f"--check-model={tmp_path.resolve() / 'a b.glb'}"


def test_a_refused_file_fails_the_import_with_the_engines_sentence(tmp_path):
    verdict = artgen_model.check_model(stand_in(tmp_path, REFUSES), tmp_path / "a.glb")
    assert verdict == {"passed": False, "failed": ["import"], "error": "the file is empty", "metrics": {}}


@pytest.mark.parametrize("body, reason", [
    ('print("no such flag", file=sys.stderr); sys.exit(2)', "exit 2.*no such flag"),
    ('print("started")', "exit 0"),
    (READS + "; sys.exit(3)", "exit 3"),
    ("import time; time.sleep(30)", "in 0.5 s"),
])
def test_a_program_without_a_verdict_is_not_a_failed_model(tmp_path, body, reason):
    verdict = artgen_model.check_model(stand_in(tmp_path, body), tmp_path / "a.glb", timeout=0.5 if "sleep" in body else 30)
    assert verdict["passed"] is None and set(verdict) == {"passed", "error"}
    assert re.search(reason, verdict["error"]), verdict


def test_a_program_that_cannot_be_run_says_so(tmp_path):
    verdict = artgen_model.check_model(tmp_path / "missing", tmp_path / "a.glb")
    assert verdict["passed"] is None and "cannot be run" in verdict["error"]


def test_a_run_with_the_engine_program_records_its_verdict(game, tmp_path):
    made, events = run(game, tmp_path / "out", count=1, engine_program=stand_in(tmp_path, REFUSES))
    assert made[0].provenance["checks"]["error"] == "the file is empty"
    assert events[0]["checks"] == {"passed": False, "failed": ["import"], "error": "the file is empty"}
    assert artgen_service.count_passing(made) == 0


def test_the_program_is_the_given_one_else_the_local_setting():
    assert artgen_model.engine_program() is None
    comfyui_check.LOCAL_SETTINGS.write_text(json.dumps({"engineProgram": "build/Game"}), encoding="utf-8")
    assert artgen_model.engine_program() == "build/Game"
    assert artgen_model.engine_program("other/Game") == "other/Game"


# --- the command line


def generate(game, *flags):
    return artgen.main(["generate", "--generator", "fake", "--game-root", str(game), "--preset", "toy", "--subject", "rook",
                        "--count", "1", "--seed", "7", "--json", *flags])


def test_generate_takes_the_engine_program_of_the_flag_or_the_settings(game, tmp_path, capsys):
    program = stand_in(tmp_path, READS)
    assert generate(game, "--engine", str(program)) == 0
    done = json.loads(capsys.readouterr().out.strip().splitlines()[-1])
    assert done["images"][0]["passed"] is True
    comfyui_check.LOCAL_SETTINGS.write_text(json.dumps({"engineProgram": str(program)}), encoding="utf-8")
    assert generate(game) == 0
    assert json.loads(capsys.readouterr().out.strip().splitlines()[-1])["images"][0]["passed"] is True


def test_check_judges_a_glb_by_the_engine_beside_a_png(tmp_path, capsys):
    model = tmp_path / "a.glb"
    model.write_bytes(tiny_glb((1, 2, 3)))
    assert artgen.main(["check", str(model)]) == 2
    assert "--engine" in capsys.readouterr().err
    assert artgen.main(["check", str(model), "--engine", str(stand_in(tmp_path, READS))]) == 0
    assert artgen.main(["check", str(model), "--engine", str(stand_in(tmp_path, REFUSES))]) == 1
    assert "FAILED import: the file is empty" in capsys.readouterr().out
    assert artgen.main(["check", str(model), "--engine", str(tmp_path / "missing")]) == 1
    assert "not checked" in capsys.readouterr().out
    assert artgen.main(["check", str(tmp_path / "none.glb"), "--engine", str(tmp_path / "missing")]) == 2


# --- the bridge


def run_in_bridge(game, engine_program):
    editor = FakeEditor(game)
    bridge = artgen_bridge.Bridge(editor, FakeGenerator(), log=lambda *a: None, engine_program=engine_program)
    bridge.tick()
    bridge.tick()
    editor.request("toy", "rook", count=1, seed=7)
    deadline = time.monotonic() + WAIT_LIMIT_S
    while editor.run["state"] in ("Queued", "Running") and time.monotonic() < deadline:
        bridge.tick()
        time.sleep(0.01)
    assert editor.run["state"] == "Done", editor.run
    return editor


def test_the_bridge_reports_a_model_and_judges_it_by_its_own_program(game, tmp_path):
    editor = run_in_bridge(game, stand_in(tmp_path, READS))
    assert {row["name"]: row.get("kind") for row in editor.polls[-1]["presets"]}["toy"] == "model"
    variant = editor.run["variants"][0]
    assert variant["kind"] == "model" and variant["path"].endswith("rook_7.glb")
    assert json.loads(Path(variant["provenance"]).read_text(encoding="utf-8"))["checks"]["passed"] is True


@pytest.mark.parametrize("flags, program", [(["--engine", "of/the/flag"], "of/the/flag"), ([], "of/the/settings")])
def test_the_bridge_takes_the_program_of_its_flag_else_of_the_settings(monkeypatch, flags, program):
    comfyui_check.LOCAL_SETTINGS.write_text(json.dumps({"engineProgram": "of/the/settings"}), encoding="utf-8")
    served = {}
    monkeypatch.setattr(artgen_bridge, "serve", lambda *args, **options: served.update(options))
    assert artgen_bridge.main(["--generator", "fake", *flags]) == 0
    assert served["engine_program"] == program


# --- the picks of a CI run


@pytest.fixture
def picked(tmp_path, monkeypatch):
    """The `.glb` files of a model run as picks."""
    blender = fake_blender.install(tmp_path / "blender")
    monkeypatch.setattr(artgen_blender, "find_blender", lambda explicit=None: explicit or blender.program)
    source_game = tmp_path / "source_game"
    write_model_preset(source_game)
    monkeypatch.setenv(ci_generate.SUBJECT_ENV, "white rook")
    out = tmp_path / "source"
    assert ci_generate.main(["--game-root", str(source_game), "--preset", "toy", "--count", "1", "--seed", "7",
                             "--out", str(out), "--generator", "fake"]) == ci_generate.EXIT_OK
    return artgen_ci_models.models_folder(out)


def test_a_glb_pick_is_named_past_the_models_the_game_has(picked, tmp_path):
    assets = tmp_path / "game" / "assets" / "artgen"
    assets.mkdir(parents=True)
    (assets / "White_Rook_1.glb").write_bytes(b"x")
    picks = artgen_picks.find(picked)
    assert [(pick.kind, pick.path.name) for pick in picks] == [("model", "white_rook_7.glb")]
    assert artgen_picks.derive_names(picks, artgen_picks.taken_names(tmp_path / "game")) == ["white_rook_2"]


def test_a_model_pick_is_accepted_by_name(picked, tmp_path, capsys):
    editor = ImportEditor(tmp_path)
    picks = artgen_picks.find(picked)
    answers = artgen_import.import_picks(editor, picks, ["rook"])
    assert [run["preset"]["workflow"] for run in editor.runs] == [WORKFLOW]
    assert editor.runs[0]["variants"][0]["kind"] == "model"
    assert [params for _, params, _ in editor.accepts] == [{"seed": 7, "name": "rook"}]
    assert artgen.accepted_line(picks[0], "rook", answers[0]) == "accepted rook: assets/artgen/rook.glb, 4 triangles"


# --- the engine itself


def test_the_engine_reads_what_the_fake_generator_writes(game, tmp_path):
    exe = debug_stress_executable()
    if exe is None:
        pytest.skip("no Debug BagiStress build")
    made, _ = run(game, tmp_path / "out", count=1, engine_program=exe)
    verdict = made[0].provenance["checks"]
    assert verdict["passed"] is True, verdict
    assert (verdict["metrics"]["triangles"], verdict["metrics"]["materials"], verdict["metrics"]["warnings"]) == (4, 1, [])
