"""`artgen.py stock`: a model somebody else made, with its attribution. The refusals and `--dry-run` need no engine; the case that
takes a file through the real editor (the Debug BagiStress) is skipped when that build is missing or has no editor."""

import contextlib
import hashlib
import json
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(ARTGEN_DIR.parent / "control"))

import artgen  # noqa: E402
import artgen_import  # noqa: E402
import artgen_stock  # noqa: E402
import headless_check  # noqa: E402
from artgen_generators import tiny_glb  # noqa: E402
from test_artgen_headless import debug_stress_executable  # noqa: E402
from test_artgen_cleanup import CLEANED, CLEANS, LEVELLED, REPORT, blender_in, spy_in  # noqa: E402
from test_artgen_import import ImportEditor  # noqa: E402
from test_artgen_model import REFUSES, stand_in  # noqa: E402

ENGINE_ROOT = ARTGEN_DIR.parents[1]
STRESS = headless_check.STRESS_APP_ROOT
BUNDLE = ENGINE_ROOT / "CI" / "scripts" / "third_party_notices_bundle.py"
FIELDS = {"name": "zz_stock_rook", "title": "Old rook", "author": "Jane Doe", "source": "https://example.com/rook", "licence": "CC-BY-4.0"}


def arguments(file, app_root, *flags, **change):
    words = ["stock", str(file), "--app-root", str(app_root)]
    for key, value in {**FIELDS, **change}.items():
        words += [f"--{key}", value]
    return words + list(flags)


def everything_under(folder):
    return sorted(path.relative_to(folder).as_posix() for path in folder.rglob("*"))


@pytest.fixture
def game(tmp_path):
    root = tmp_path / "game"
    (root / "assets").mkdir(parents=True)
    return root


@pytest.fixture
def model(tmp_path):
    file = tmp_path / "Rook.glb"
    file.write_bytes(tiny_glb((200, 180, 120)))
    return file


@pytest.fixture(autouse=True)
def no_configured_engine(monkeypatch):
    monkeypatch.setattr(artgen.artgen_model, "engine_program", lambda explicit=None: explicit)


def test_a_dry_run_lists_the_file_and_writes_nothing(game, model, capsys):
    before = everything_under(game)
    assert artgen.main(arguments(model, game, "--dry-run")) == artgen.EXIT_OK
    output = capsys.readouterr().out
    assert "assets/artgen/zz_stock_rook.glb" in output
    assert "a row in THIRD_PARTY_NOTICES.md" in output
    assert artgen.main(arguments(model, game, "--dry-run", licence="CC0-1.0")) == artgen.EXIT_OK
    assert "no row in THIRD_PARTY_NOTICES.md" in capsys.readouterr().out
    assert everything_under(game) == before


@pytest.mark.parametrize("metrics", [{"triangles": 900},
                                     {"triangles": 1300, "levels": [{"triangles": 900}, {"triangles": 400}]}],
                         ids=["no levels", "levels"])
def test_the_line_of_a_file_says_the_triangles_of_level_0(game, model, monkeypatch, capsys, metrics):
    monkeypatch.setattr(artgen.artgen_model, "check_model", lambda program, path: {"passed": True, "failed": [], "metrics": metrics})
    assert artgen.main(arguments(model, game, "--dry-run", "--exe", "editor")) == artgen.EXIT_OK, capsys.readouterr().err
    assert "(900 triangles)" in capsys.readouterr().out


@pytest.mark.parametrize("change", [{"licence": "CC-BY-NC-4.0"}, {"title": "a | b"}, {"author": "a`b"}, {"source": "a\nb"},
                                    {"title": " "}, {"name": "../rook"}])
def test_a_field_that_cannot_stand_in_the_notices_is_refused(game, model, capsys, change):
    before = everything_under(game)
    assert artgen.main(arguments(model, game, "--dry-run", **change)) == artgen.EXIT_USAGE
    assert capsys.readouterr().err.startswith("error: ")
    assert everything_under(game) == before


def test_a_taken_name_needs_replace(game, model, capsys):
    held = game / "assets" / "artgen"
    held.mkdir()
    (held / "zz_stock_rook.glb").write_bytes(b"x")
    assert artgen.main(arguments(model, game, "--dry-run")) == artgen.EXIT_USAGE
    assert "--replace" in capsys.readouterr().err
    assert artgen.main(arguments(model, game, "--dry-run", "--replace")) == artgen.EXIT_OK


def test_a_file_that_is_no_model_is_refused(game, tmp_path, capsys):
    other = tmp_path / "rook.fbx"
    other.write_bytes(b"x")
    for file in (other, tmp_path / "gone.glb"):
        assert artgen.main(arguments(file, game, "--dry-run")) == artgen.EXIT_USAGE
    refusing = stand_in(tmp_path, REFUSES)
    rook = tmp_path / "rook.glb"
    rook.write_bytes(b"")
    assert artgen.main(arguments(rook, game, "--exe", str(refusing))) == artgen.EXIT_USAGE
    assert "the file is empty" in capsys.readouterr().err
    assert not (game / "artgen").exists()


def test_taking_a_file_in_needs_the_editor(game, model, capsys):
    assert artgen.main(arguments(model, game)) == artgen.EXIT_USAGE
    assert "--exe" in capsys.readouterr().err


def test_the_staged_file_carries_its_attribution_to_the_accept(game, model, tmp_path, monkeypatch, capsys):
    editor = ImportEditor(tmp_path)
    monkeypatch.setattr(artgen_import, "launch_editor", lambda exe, root: contextlib.nullcontext(editor))
    monkeypatch.setattr(artgen.artgen_model, "engine_program", lambda explicit=None: None)
    assert artgen.main(arguments(model, game, "--exe", "editor")) == artgen.EXIT_OK, capsys.readouterr().err

    staged = game / artgen_stock.STAGE_FOLDER / "zz_stock_rook.glb"
    assert staged.read_bytes() == model.read_bytes()
    record = json.loads(staged.with_name("zz_stock_rook.artgen.json").read_text(encoding="utf-8"))
    assert record["attribution"] == {key: FIELDS[key] for key in artgen_stock.FIELDS}
    assert editor.runs[0]["variants"][0]["kind"] == "model"
    assert [params for _, params, _ in editor.accepts] == [{"seed": 0, "name": "zz_stock_rook"}]


# --- --clean


@pytest.fixture
def blender(tmp_path):
    (tmp_path / "blender").mkdir()
    return blender_in(tmp_path / "blender")


@pytest.fixture
def editor(tmp_path, monkeypatch):
    fake = ImportEditor(tmp_path)
    monkeypatch.setattr(artgen_import, "launch_editor", lambda exe, root: contextlib.nullcontext(fake))
    return fake


def test_a_cleaned_stock_model_is_staged_with_its_attribution_and_its_cleanup(game, model, blender, editor, capsys):
    original = model.read_bytes()
    assert artgen.main(arguments(model, game, "--exe", "editor", "--clean", "--blender", str(blender))) == artgen.EXIT_OK, capsys.readouterr().err
    assert "triangles 9000 -> 800" in capsys.readouterr().out
    staged = game / artgen_stock.STAGE_FOLDER / "zz_stock_rook.glb"
    assert staged.read_bytes() == CLEANED and model.read_bytes() == original
    record = json.loads(staged.with_name("zz_stock_rook.artgen.json").read_text(encoding="utf-8"))
    assert record["attribution"]["author"] == "Jane Doe"
    assert record["cleanup"]["triangles"] == REPORT["triangles"]
    assert record["cleanup"]["raw"] == {"file": "Rook.glb", "bytes": len(original), "sha256": hashlib.sha256(original).hexdigest()}
    assert everything_under(game / artgen_stock.STAGE_FOLDER) == ["zz_stock_rook.artgen.json", "zz_stock_rook.glb"]


def test_the_engine_judges_the_cleaned_file_and_not_the_original(game, model, blender, editor, tmp_path, monkeypatch, capsys):
    asked = []

    def check_model(program, path):
        asked.append(Path(path).read_bytes())
        return {"passed": True, "failed": [], "metrics": {"triangles": 800}}

    monkeypatch.setattr(artgen.artgen_model, "check_model", check_model)
    assert artgen.main(arguments(model, game, "--exe", "editor", "--clean", "--blender", str(blender))) == artgen.EXIT_OK, capsys.readouterr().err
    assert asked == [CLEANED]
    staged = game / artgen_stock.STAGE_FOLDER / "zz_stock_rook.artgen.json"
    assert json.loads(staged.read_text(encoding="utf-8"))["checks"]["passed"] is True


def test_a_failing_cleanup_is_exit_1_and_stages_nothing(game, model, tmp_path, editor, capsys):
    (tmp_path / "blender").mkdir()
    failing = blender_in(tmp_path / "blender", "print('ARTGEN_CLEAN {\"ok\": false, \"error\": \"no armature\"}'); sys.exit(1)")
    assert artgen.main(arguments(model, game, "--exe", "editor", "--clean", "--blender", str(failing))) == artgen.EXIT_FAILED
    assert "no armature" in capsys.readouterr().err
    assert not (game / "artgen").exists() and editor.runs == []


def test_a_cleaned_stock_model_gets_its_levels_from_the_engine(game, model, blender, editor, tmp_path, monkeypatch, capsys):
    spy = spy_in(tmp_path)
    flags = ["--exe", str(spy.program), "--clean", "--blender", str(blender), "--lods", "2"]
    assert artgen.main(arguments(model, game, *flags)) == artgen.EXIT_OK, capsys.readouterr().err
    assert "levels of detail: 800, 320, 128 triangles" in capsys.readouterr().out
    staged = game / artgen_stock.STAGE_FOLDER / "zz_stock_rook.glb"
    assert staged.read_bytes() == LEVELLED
    assert json.loads(staged.with_name("zz_stock_rook.artgen.json").read_text(encoding="utf-8"))["cleanup"]["lods"]["ok"] is True
    assert spy.asked()[0].endswith(" --model-lods-levels=2")


def test_the_budgets_reach_the_script(game, model, tmp_path, editor, capsys):
    (tmp_path / "blender").mkdir()
    record = tmp_path / "args.json"
    body = f"import json\njson.dump(sys.argv, open({str(record)!r}, 'w'))\n"
    recording = blender_in(tmp_path / "blender", body + CLEANS)
    budgets = ["--triangles", "1234", "--collision-parts", "3"]
    assert artgen.main(arguments(model, game, "--exe", "editor", "--clean", "--blender", str(recording), *budgets)) == artgen.EXIT_OK
    args = json.loads(record.read_text(encoding="utf-8"))
    assert args[args.index("--triangles") + 1] == "1234" and args[args.index("--collision-parts") + 1] == "3"


@pytest.mark.parametrize("flags", [["--triangles", "100"], ["--collision-parts", "1"], ["--blender", "blender"], ["--clean", "--triangles", "0"],
                                   ["--clean", "--collision-parts", "33"], ["--lods", "2"], ["--clean", "--lods", "0"], ["--clean", "--lods", "3"]])
def test_the_budget_and_the_program_belong_to_clean_and_the_budget_is_in_range(game, model, capsys, flags):
    assert artgen.main(arguments(model, game, "--dry-run", *flags)) == artgen.EXIT_USAGE
    assert capsys.readouterr().err.startswith("error: ")


def test_clean_without_a_blender_is_refused_before_the_editor_starts(game, model, tmp_path, monkeypatch, capsys):
    monkeypatch.setattr(artgen.artgen_blender, "find_blender", lambda explicit=None: None)
    launched = []
    monkeypatch.setattr(artgen_import, "launch_editor", lambda exe, root: launched.append(exe))
    assert artgen.main(arguments(model, game, "--exe", "editor", "--clean")) == artgen.EXIT_USAGE
    assert "no Blender" in capsys.readouterr().err
    assert launched == [] and not (game / "artgen").exists()


def test_a_dry_run_with_clean_finds_blender_and_runs_nothing(game, model, tmp_path, capsys):
    ran = tmp_path / "ran.txt"
    (tmp_path / "blender").mkdir()
    program = blender_in(tmp_path / "blender", f"open({str(ran)!r}, 'w').write('x')")
    before = everything_under(game)
    assert artgen.main(arguments(model, game, "--dry-run", "--clean", "--blender", str(program))) == artgen.EXIT_OK
    assert "cleaned first" in capsys.readouterr().out
    assert not ran.exists() and everything_under(game) == before


def test_the_editors_row_is_one_the_release_bundle_takes(model, tmp_path, capsys):
    exe = debug_stress_executable()
    if exe is None:
        pytest.skip("no Debug BagiStress build")
    notices = STRESS / artgen_stock.NOTICES_FILE
    staged = STRESS / artgen_stock.STAGE_FOLDER / "zz_stock_rook.glb"
    with headless_check.accepting_into(STRESS), contextlib.ExitStack() as cleanup:
        cleanup.callback(staged.unlink, missing_ok=True)
        cleanup.callback(staged.with_name("zz_stock_rook.artgen.json").unlink, missing_ok=True)
        code = artgen.main(arguments(model, STRESS, "--exe", str(exe), "--replace"))
        captured = capsys.readouterr()
        if code == artgen.EXIT_USAGE and "has no editor" in captured.err:
            pytest.skip("this build has no editor")
        assert code == artgen.EXIT_OK, captured.err
        assert (STRESS / headless_check.SPRITES_FOLDER / "zz_stock_rook.glb").read_bytes() == model.read_bytes()
        assert "Old rook" in notices.read_text(encoding="utf-8")

        bundle = tmp_path / "bundle.txt"
        subprocess.run([sys.executable, str(BUNDLE), "build", "--root", str(ENGINE_ROOT), "--out", str(bundle), "--app-notices", str(notices)],
                       check=True, capture_output=True)
        text = bundle.read_text(encoding="utf-8")
        assert "Old rook" in text and "assets/artgen/zz_stock_rook.glb" in text and "CC BY 4.0" in text
