"""`artgen.py rig` and the run of the rigging script (artgen_blender.rig_model) with a stand-in program, without Blender. The real
script is tested in test_artgen_rig.py."""

import json
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen  # noqa: E402
import artgen_blender  # noqa: E402
from artgen_generators import tiny_glb  # noqa: E402
from test_artgen_cleanup import blender_in, glb, places  # noqa: E402, F401
from test_artgen_model import READS, REFUSES, stand_in  # noqa: E402

RIGGED = b"rigged bytes"
REPORT = {"ok": True, "joints": 22, "clips": ["idle", "walk"], "fallbackVertices": 0}
SENTENCE = "the model does not stand on two legs"


def rigs(report=REPORT):
    """A body of a stand-in Blender that writes `--output` and prints the report line."""
    return (
        "args = sys.argv[1:]\n"
        "open(args[args.index('--output') + 1], 'wb').write(%r)\n"
        "print('ARTGEN_RIG ' + %r)\n"
    ) % (RIGGED, json.dumps(report))


REFUSING_BLENDER = "print('ARTGEN_RIG ' + %r); sys.exit(1)" % json.dumps({"ok": False, "error": SENTENCE})


def engine_in(folder, body=READS):
    (folder / "judge").mkdir(exist_ok=True)
    return stand_in(folder / "judge", body)


def cli(*arguments):
    return artgen.main(["rig", *[str(argument) for argument in arguments]])


def test_the_rigging_script_is_the_one_run(tmp_path):
    record = tmp_path / "args.json"
    body = f"import json\njson.dump(sys.argv[1:], open({str(record)!r}, 'w'))\n" + rigs()
    target = tmp_path / "out.glb"
    answer = artgen_blender.rig_model(blender_in(tmp_path, body), tmp_path / "in.glb", target)
    assert answer == {"ok": True, "report": REPORT} and target.read_bytes() == RIGGED
    args = json.loads(record.read_text(encoding="utf-8"))
    assert args[5] == str(artgen_blender.RIG_SCRIPT) and Path(artgen_blender.RIG_SCRIPT).is_file()


def test_rig_says_the_joints_the_clips_and_the_verdict(glb, tmp_path, capsys):
    out = tmp_path / "out.glb"
    assert cli(glb, "--out", out, "--blender", blender_in(tmp_path, rigs()), "--engine", engine_in(tmp_path)) == 0
    assert capsys.readouterr().out.splitlines() == [f"{out}: joints 22, clips idle, walk", f"{out}: passed"]
    assert out.read_bytes() == RIGGED and glb.read_bytes() == tiny_glb((1, 2, 3))


def test_rig_warns_of_vertices_without_an_automatic_weight(glb, tmp_path, capsys):
    program = blender_in(tmp_path, rigs(REPORT | {"fallbackVertices": 7}))
    assert cli(glb, "--out", tmp_path / "out.glb", "--blender", program) == 0
    printed = capsys.readouterr().out
    assert "warning: 7 vertices" in printed and "not checked" in printed


def test_rig_json_holds_the_report_and_the_verdict(glb, tmp_path, capsys):
    out = tmp_path / "out.glb"
    assert cli(glb, "--out", out, "--blender", blender_in(tmp_path, rigs()), "--engine", engine_in(tmp_path), "--json") == 0
    answer = json.loads(capsys.readouterr().out)
    assert answer["ok"] is True and answer["report"] == REPORT and answer["checks"]["passed"] is True


def test_a_refused_model_leaves_no_file_and_says_why(glb, tmp_path, capsys):
    folder = tmp_path / "out"
    assert cli(glb, "--out", folder / "a.glb", "--blender", blender_in(tmp_path, REFUSING_BLENDER)) == 1
    assert f"the rigging failed: {SENTENCE}" in capsys.readouterr().err
    assert list(folder.iterdir()) == []


@pytest.mark.parametrize("engine, said", [(REFUSES, "FAILED import"), ("print('a game starting')", "not checked")])
def test_rig_exits_1_when_the_engine_refuses_or_gives_no_verdict(glb, tmp_path, capsys, engine, said):
    program = blender_in(tmp_path, rigs())
    assert cli(glb, "--out", tmp_path / "out.glb", "--blender", program, "--engine", engine_in(tmp_path, engine)) == 1
    assert said in capsys.readouterr().out


def test_rig_refuses_what_it_can_see_is_wrong_with_exit_2(glb, tmp_path, places, capsys):
    blender = blender_in(tmp_path, rigs())
    text = tmp_path / "in.txt"
    text.write_text("x", encoding="utf-8")
    cases = [
        ([tmp_path / "none.glb", "--out", tmp_path / "o.glb", "--blender", blender], "there is no file"),
        ([text, "--out", tmp_path / "o.glb", "--blender", blender], "only a binary glTF is rigged"),
        ([glb, "--out", glb, "--blender", blender], "never overwritten"),
        ([glb, "--out", tmp_path / "o.txt", "--blender", blender], "must name a .glb"),
        ([glb, "--out", tmp_path / "o.glb"], "no Blender found"),
    ]
    for arguments, said in cases:
        assert cli(*arguments) == 2, arguments
        assert said in capsys.readouterr().err
    assert not (tmp_path / "o.glb").exists()
