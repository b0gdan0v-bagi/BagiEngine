"""Pictures of models without a real Blender (model3d/model_views.py): what is selected and refused, what lands in the output folder,
and what becomes of a Blender that fails, dies or stalls, with a stand-in program. The real script is tested in
test_model_views_blender.py."""

import hashlib
import json
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(ARTGEN_DIR / "model3d"))

import artgen_blender  # noqa: E402
import model_views  # noqa: E402
from test_artgen_model import stand_in  # noqa: E402

BOUNDS = {"min": [0.0, 0.0, 0.0], "max": [1.0, 2.0, 3.0], "size": [1.0, 2.0, 3.0]}
# Short enough for a test to sit it out, long enough for a loaded machine to start the stand-in within it
STALL_LIMIT_S = 10.0
STALL_SLEEP_S = 30
# What the real script does with its job, with the behaviour taken from the model's name
BLENDER_BODY = """
import json, os, time
args = sys.argv[1:]
with open(args[args.index('--job') + 1], encoding='utf-8') as file:
    models = json.load(file)['models']
with open(%(log)r, 'a', encoding='utf-8') as log:
    log.write(json.dumps([os.path.basename(model['source']) for model in models]) + '\\n')

def say(**event):
    print('ARTGEN_VIEW ' + json.dumps(event), flush=True)

print('noise of Blender', flush=True)
for index, model in enumerate(models):
    name = os.path.basename(model['source'])
    say(event='start', index=index)
    if name.startswith('dies'):
        os._exit(3)
    if name.startswith('stalls'):
        time.sleep(%(sleep)d)
        os._exit(0)  # on Windows it outlives the killed .bat and must write nothing
    if not name.startswith('nopicture'):
        with open(model['picture'], 'wb') as file:
            file.write(b'picture of ' + name.encode())
    if name.startswith('bad'):
        say(event='done', index=index, ok=False, error='holds no mesh')
    else:
        say(event='done', index=index, ok=True, triangles=4, bounds=%(bounds)r)
"""


class StandIn:
    def __init__(self, folder, body=BLENDER_BODY):
        folder.mkdir()
        self.log = folder / "runs.txt"
        values = {"log": str(self.log), "sleep": STALL_SLEEP_S, "bounds": BOUNDS}
        self.program = str(stand_in(folder, body % values))

    def runs(self):
        """The file names of every job the program was started with."""
        if not self.log.is_file():
            return []
        return [json.loads(line) for line in self.log.read_text(encoding="utf-8").splitlines()]


@pytest.fixture
def blender(tmp_path):
    return StandIn(tmp_path / "program")


def write_models(folder, *names):
    for name in names:
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"glb of " + name.encode())
    return folder


def files_of(folder):
    """Every file under `folder` with its bytes."""
    return {path.relative_to(folder).as_posix(): path.read_bytes() for path in folder.rglob("*") if path.is_file()}


def make(source, out, program):
    told = []
    return model_views.make_views(source, out, program, told.append), told


def sidecar_of(path):
    return json.loads(path.read_text(encoding="utf-8"))


# --- selection and what lands in --out


def test_a_folder_gives_a_picture_per_model_in_mirrored_folders(tmp_path, blender):
    source = write_models(tmp_path / "in", "cup.glb", "cup.raw.glb", "Lamp.GLB", "a/teapot_1.glb", "b/c/teapot_1.glb", "notes.txt")
    before = files_of(source)
    answer, told = make(source, tmp_path / "out", blender.program)
    assert answer["ok"] and answer["error"] is None and len(answer["made"]) == 4
    made = files_of(tmp_path / "out")
    names = ("cup", "Lamp", "a/teapot_1", "b/c/teapot_1")
    assert set(made) == {name + suffix for name in names for suffix in (".png", ".artgen.json")}
    assert made["b/c/teapot_1.png"] == b"picture of teapot_1.glb"
    assert sidecar_of(tmp_path / "out" / "Lamp.artgen.json")["modelFile"]["file"] == "Lamp.GLB"
    assert told[-1].startswith("4 of 4 ")
    assert files_of(source) == before


def test_one_file_is_taken_alone(tmp_path, blender):
    source = write_models(tmp_path / "in", "cup.glb", "lamp.glb")
    answer, _ = make(source / "cup.glb", tmp_path / "out", blender.program)
    assert answer["ok"]
    assert set(files_of(tmp_path / "out")) == {"cup.png", "cup.artgen.json"}


def test_the_sidecar_is_the_models_provenance_with_the_facts_of_the_file(tmp_path, blender):
    source = write_models(tmp_path / "in", "cup.glb", "lamp.glb")
    provenance = {"format": 1, "kind": "model", "subject": "a cup", "seed": 7, "model": "trellis"}
    (source / "cup.artgen.json").write_text(json.dumps(provenance), encoding="utf-8")
    make(source, tmp_path / "out", blender.program)
    facts = {"file": "cup.glb", "sha256": hashlib.sha256(b"glb of cup.glb").hexdigest(), "triangles": 4, "bounds": BOUNDS}
    assert sidecar_of(tmp_path / "out" / "cup.artgen.json") == provenance | {"modelFile": facts}
    assert list(sidecar_of(tmp_path / "out" / "lamp.artgen.json")) == ["modelFile"]


def test_the_record_an_accept_wrote_goes_before_one_of_the_stem(tmp_path, blender):
    source = write_models(tmp_path / "in", "cup.glb")
    (source / "cup.glb.artgen.json").write_text('{"subject": "of the model"}', encoding="utf-8")
    (source / "cup.artgen.json").write_text('{"subject": "of a picture"}', encoding="utf-8")
    make(source, tmp_path / "out", blender.program)
    assert sidecar_of(tmp_path / "out" / "cup.artgen.json")["subject"] == "of the model"


@pytest.mark.parametrize("text", ["{broken", "[1, 2]"])
def test_a_provenance_that_is_no_object_is_said_and_left_out(tmp_path, blender, text):
    source = write_models(tmp_path / "in", "cup.glb")
    (source / "cup.artgen.json").write_text(text, encoding="utf-8")
    answer, told = make(source, tmp_path / "out", blender.program)
    assert answer["ok"]
    assert list(sidecar_of(tmp_path / "out" / "cup.artgen.json")) == ["modelFile"]
    assert any("cup.artgen.json" in line for line in told)


# --- failures


def test_a_failed_model_leaves_the_others_made_and_no_picture_of_its_own(tmp_path, blender, capsys):
    source = write_models(tmp_path / "in", "a.glb", "bad.glb", "nopicture.glb", "z.glb")
    out = tmp_path / "out"
    out.mkdir()
    for name in ("bad.png", "bad.artgen.json", "nopicture.png"):
        (out / name).write_bytes(b"of an earlier run")
    assert model_views.main([str(source), "--out", str(out), "--blender", blender.program]) == 1
    assert set(files_of(out)) == {"a.png", "a.artgen.json", "z.png", "z.artgen.json"}
    lines = capsys.readouterr().out.splitlines()
    assert any("bad: failed: holds no mesh" in line for line in lines)
    assert lines[-1].startswith("2 of 4 ") and str(out) in lines[-1]


@pytest.mark.parametrize("culprit, limit", [("dies", None), ("stalls", STALL_LIMIT_S)])
def test_a_blender_that_ends_or_stalls_on_a_model_is_started_again_for_the_rest(tmp_path, blender, monkeypatch, culprit, limit):
    if limit:
        monkeypatch.setattr(model_views, "MODEL_TIMEOUT_S", limit)
    source = write_models(tmp_path / "in", "a.glb", f"{culprit}.glb", "z.glb")
    answer, _ = make(source, tmp_path / "out", blender.program)
    assert [failure["model"] for failure in answer["failed"]] == [culprit]
    assert set(files_of(tmp_path / "out")) == {"a.png", "a.artgen.json", "z.png", "z.artgen.json"}
    assert blender.runs() == [["a.glb", f"{culprit}.glb", "z.glb"], ["z.glb"]]


def test_a_blender_that_starts_no_model_is_run_once_and_fails_them_all(tmp_path):
    body = "open(%(log)r, 'a').write('[]\\n'); print('no display'); sys.exit(7)"
    program = StandIn(tmp_path / "program", body)
    source = write_models(tmp_path / "in", "a.glb", "b.glb")
    answer, _ = make(source, tmp_path / "out", program.program)
    assert len(program.runs()) == 1
    assert [failure["model"] for failure in answer["failed"]] == ["a", "b"]
    assert all("7" in failure["error"] and "no display" in failure["error"] for failure in answer["failed"])
    assert files_of(tmp_path / "out") == {}


def test_an_error_of_the_system_in_mid_run_fails_only_the_models_left(tmp_path, blender, monkeypatch):
    real = model_views._Run._pass
    passes = []

    def full_disk(run, job):
        passes.append(job)
        if len(passes) > 1:
            raise OSError("no space left")
        return real(run, job)

    monkeypatch.setattr(model_views._Run, "_pass", full_disk)
    source = write_models(tmp_path / "in", "a.glb", "dies.glb", "z.glb")
    answer, _ = make(source, tmp_path / "out", blender.program)
    assert answer["error"] is None and not answer["ok"]
    assert answer["made"] == [str(tmp_path / "out" / "a.png")]
    assert [failure["model"] for failure in answer["failed"]] == ["dies", "z"]
    assert "no space left" in answer["failed"][1]["error"]


# --- refusals


@pytest.mark.parametrize("given", ["missing", "empty", "cup.raw.glb", "notes.txt"])
def test_a_source_with_no_model_is_refused(tmp_path, blender, given):
    source = write_models(tmp_path / "in", "cup.raw.glb", "notes.txt")
    (source / "empty").mkdir()
    assert model_views.main([str(source / given), "--out", str(tmp_path / "out"), "--blender", blender.program]) == 2
    assert blender.runs() == [] and not (tmp_path / "out").exists()


def test_no_blender_is_refused(tmp_path, monkeypatch, capsys):
    monkeypatch.setattr(artgen_blender, "find_blender", lambda explicit=None: None)
    source = write_models(tmp_path / "in", "cup.glb")
    assert model_views.main([str(source), "--out", str(tmp_path / "out")]) == 2
    assert "Blender" in capsys.readouterr().err
    assert not (tmp_path / "out").exists()


@pytest.mark.parametrize("out", [".", "other"])
def test_a_folder_that_holds_the_model_is_not_written_into(tmp_path, blender, out):
    source = write_models(tmp_path / "in", "a.glb", "sub/cup.glb", "other/a.glb")
    (source / "a.artgen.json").write_text('{"seed": 1}', encoding="utf-8")
    (source / "a.png").write_bytes(b"kept")
    before = files_of(source)
    selected = source if out == "." else source / "a.glb"
    assert model_views.main([str(selected), "--out", str(source / out), "--blender", blender.program]) == 2
    assert blender.runs() == []
    assert files_of(source) == before
