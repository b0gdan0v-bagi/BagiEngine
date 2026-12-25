"""artgen_import.py and `artgen.py accept --ci-run` over an editor kept in Python (the contract of src/Widgets/ArtGen/ArtGenSession) and a
fake `bagi-ci`: one run per preset and kind, the pick's own files and seeds reach the editor's Accept, the names are the checked ones."""

import contextlib
import dataclasses
import json
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(ARTGEN_DIR.parent / "control"))

import artgen  # noqa: E402
import artgen_import  # noqa: E402
import artgen_picks  # noqa: E402
import fake_bagi_ci  # noqa: E402
from bagi_control_client import ControlError  # noqa: E402
from test_artgen_bridge import FakeEditor  # noqa: E402

RUNS = [("sprite", "white knight", 2, 10), ("icon", "gem", 1, 40), ("sfx", "wood knock", 1, 70)]


class ImportEditor(FakeEditor):
    """The fake editor of the bridge's tests with the two methods an import adds: `artgen_generate` queues a run (a draft) and
    `artgen_accept` takes a variant of the current run by its seed."""

    def __init__(self, app_root):
        super().__init__(app_root)
        self.history = []
        self.accepts = []
        self.fail_accept_of = None
        self.hand_over = True

    def call(self, method, params=None):
        if method == "artgen_generate":
            if self.run and self.run["state"] in ("Queued", "Running"):
                raise ControlError("artgen_busy", "a run is in work; cancel it or wait")
            if self.run:
                self.history.append(self.run)
            self.calls.append((method, params))
            self.request(params["preset"], params["subject"], params["count"], params["seed"], presetName=params["presetName"])
            return {"id": self.run["id"], "serviceConnected": True}
        if method == "artgen_poll" and not self.hand_over:
            self.calls.append((method, params))
            return {"appRoot": self.app_root}
        if method == "artgen_accept":
            self.calls.append((method, params))
            variant = next((v for v in self.run["variants"] if v["seed"] == params["seed"]), None)
            if variant is None:
                raise ControlError("artgen_no_variant", f"no variant with seed {params['seed']}")
            name = params.get("sprite") or params["name"]
            if name == self.fail_accept_of:
                raise ControlError("artgen_accept_failed", f"cannot write {name}")
            self.accepts.append((name, params, variant))
            if variant["kind"] == "model":
                return {"model": f"assets/artgen/{name}.glb", "file": f"assets/artgen/{name}.glb", "triangles": 4}
            if variant["kind"] == "audio":
                return {"clip": name, "wav": f"assets/artgen/{name}.wav", "seconds": 1.5}
            return {"sprite": name, "png": f"assets/artgen/{name}.png", "width": 64, "height": 48}
        return super().call(method, params)

    @property
    def runs(self):
        return self.history + ([self.run] if self.run else [])

    def methods(self):
        return [method for method, _ in self.calls]


@pytest.fixture
def source(tmp_path):
    return fake_bagi_ci.make_source(tmp_path / "source", RUNS)


@pytest.fixture
def game(tmp_path):
    root = tmp_path / "game"
    root.mkdir()
    return root


@pytest.fixture
def picks(source):
    return artgen_picks.find(source)


@pytest.fixture
def editor(game):
    return ImportEditor(game)


def test_one_run_per_preset_and_kind_hands_the_files_over_unchanged(editor, picks):
    names = artgen_picks.derive_names(picks, set())
    answers = artgen_import.import_picks(editor, picks, names)
    assert names == ["gem_1", "white_knight_1", "white_knight_2", "wood_knock_1"]
    assert [(run["preset"] == pick.preset_data, run["presetName"], run["subject"], run["count"], run["seed"], run["state"])
            for run, pick in zip(editor.runs, (picks[0], picks[1], picks[3]))] == [
        (True, "icon", "gem", 1, 40, "Done"), (True, "sprite", "white knight", 2, 10, "Done"), (True, "sfx", "wood knock", 1, 70, "Done")]
    sent = [variant for run in editor.runs for variant in run["variants"]]
    assert [(v["seed"], v["path"], v["provenance"], v["kind"]) for v in sent] == [
        (p.seed, str(p.path.resolve()), str(p.provenance_path.resolve()), p.kind) for p in picks]
    assert all(Path(v["path"]).is_absolute() for v in sent)
    assert [a["sprite"] if "sprite" in a else a["clip"] for a in answers] == names, "the answers come in the order of the picks"


def test_an_image_is_accepted_as_a_sprite_and_a_sound_by_name(editor, picks):
    artgen_import.import_picks(editor, picks, ["gem_1", "white_knight_1", "white_knight_2", "wood_knock_1"])
    assert [(params["seed"], sorted(set(params) - {"seed"}), params.get("sprite") or params.get("name")) for _, params, _ in editor.accepts] == [
        (40, ["sprite"], "gem_1"), (10, ["sprite"], "white_knight_1"), (11, ["sprite"], "white_knight_2"), (70, ["name"], "wood_knock_1")]


def test_the_service_polls_first_and_each_group_is_accepted_before_the_next_run(editor, picks):
    artgen_import.import_picks(editor, picks, ["a", "b", "c", "d"])
    methods = editor.methods()
    assert methods[0] == "artgen_poll" and editor.polls[0]["generator"] == "ci-picks" and editor.polls[0]["state"] == "ready"
    assert methods.count("artgen_generate") == 3
    firsts = [i for i, m in enumerate(methods) if m == "artgen_generate"]
    accepts = [i for i, m in enumerate(methods) if m == "artgen_accept"]
    assert firsts[1] > accepts[0] and firsts[2] > accepts[2], "a new run drops the variants of the old one: accept them first"


def test_a_group_of_more_than_sixteen_asks_for_sixteen(tmp_path, editor):
    source = fake_bagi_ci.make_source(tmp_path / "many", [("icon", "gem", 16, 100), ("icon", "gem two", 2, 200)])
    many = artgen_picks.find(source)
    artgen_import.import_picks(editor, many, [f"gem_{n}" for n in range(len(many))])
    assert [call["count"] for method, call in editor.calls if method == "artgen_generate"] == [16]
    assert len(editor.runs[0]["variants"]) == 18


def test_two_files_with_one_seed_are_refused_before_any_call(tmp_path, editor):
    source = fake_bagi_ci.make_source(tmp_path / "clash", [("sprite", "alpha", 1, 5), ("sprite", "beta", 1, 5)])
    with pytest.raises(artgen_picks.PicksRefused, match=r"alpha_5\.png and beta_5\.png have the same seed 5"):
        artgen_import.import_picks(editor, artgen_picks.find(source), ["a", "b"])
    assert editor.calls == []


def test_one_preset_with_two_contents_is_refused_naming_both(picks, source, editor):
    changed = picks[2].provenance_path
    data = json.loads(changed.read_text(encoding="utf-8"))
    data["presetData"]["prompt"] = "something else"
    changed.write_text(json.dumps(data), encoding="utf-8")
    with pytest.raises(artgen_picks.PicksRefused, match=r"white_knight_10\.png and white_knight_11\.png .*'sprite'"):
        artgen_import.import_picks(editor, artgen_picks.find(source), ["a", "b", "c", "d"])
    assert editor.calls == []


def test_an_accept_the_editor_refuses_ends_the_import_naming_what_stays(editor, picks):
    editor.fail_accept_of = "white_knight_2"
    with pytest.raises(artgen_import.ImportFailed) as caught:
        artgen_import.import_picks(editor, picks, ["gem_1", "white_knight_1", "white_knight_2", "wood_knock_1"])
    message = str(caught.value)
    assert "artgen_accept_failed" in message and "cannot write white_knight_2" in message and "white_knight_11.png" in message
    assert "accepted before (they stay in the app): gem_1, white_knight_1" in message
    assert [name for name, _, _ in editor.accepts] == ["gem_1", "white_knight_1"]
    assert len(editor.runs) == 2, "the sound's run is never started"


def test_the_first_refusal_says_nothing_was_accepted(editor, picks):
    editor.run = {"id": 9, "state": "Running", "variants": []}
    with pytest.raises(artgen_import.ImportFailed, match=r"artgen_busy.*nothing was accepted"):
        artgen_import.import_picks(editor, picks, ["a", "b", "c", "d"])


def test_a_run_that_is_never_handed_over_fails_with_a_clear_message(editor, picks):
    editor.hand_over = False
    with pytest.raises(artgen_import.ImportFailed, match="did not hand the run of 'icon' over"):
        artgen_import.import_picks(editor, picks, ["a", "b", "c", "d"], wait_s=0.05, sleep=lambda seconds: None)


def test_the_report_is_called_after_each_accept(editor, picks):
    seen = []
    artgen_import.import_picks(editor, picks, ["a", "b", "c", "d"], lambda pick, name, answer: seen.append((name, pick.path.name)))
    assert seen == [("a", "gem_40.png"), ("b", "white_knight_10.png"), ("c", "white_knight_11.png"), ("d", "wood_knock_70.flac")]


# `artgen.py accept`

@pytest.fixture
def cli(tmp_path, source, game, editor, monkeypatch):
    """`accept --ci-run 7` on the fake `bagi-ci` and the fake editor; `launch_editor` gives the editor and records its use."""
    monkeypatch.setenv(fake_bagi_ci.SOURCE_VARIABLE, str(source))
    monkeypatch.setenv(fake_bagi_ci.LOG_VARIABLE, str(tmp_path / "calls.log"))
    monkeypatch.setattr(artgen_picks, "BAGI_CI_COMMAND", fake_bagi_ci.command(tmp_path))
    launched = []

    @contextlib.contextmanager
    def launch(exe, app_root):
        launched.append((exe, app_root))
        yield editor

    monkeypatch.setattr(artgen_import, "launch_editor", launch)

    def accept(*extra, exe=True):
        return artgen.main(["accept", "--ci-run", "7", "--app-root", str(game), *(["--exe", "editor.exe"] if exe else []), *extra])

    accept.launched = launched
    return accept


def test_accept_downloads_into_the_runs_folder_and_accepts_every_pick(cli, editor, game, tmp_path, capsys):
    assert cli() == artgen.EXIT_OK
    assert fake_bagi_ci.read_log(tmp_path / "calls.log") == [["picks", "7", "--into", str(game / "artgen" / "out" / "ci-7")]]
    lines = capsys.readouterr().out.splitlines()
    assert "gem_1 <- generate/art/gem_40.png (gem, icon)" in lines
    assert "white_knight_2 <- generate/art/white_knight_11.png (white knight, sprite)" in lines
    assert "accepted gem_1: assets/artgen/gem_1.png, 64x48" in lines
    assert "accepted wood_knock_1: assets/artgen/wood_knock_1.wav, 1.50 s" in lines
    assert lines[-1] == "4 accepted; review with git status and commit"
    assert cli.launched == [("editor.exe", game)] and len(editor.accepts) == 4


def test_accept_into_names_the_folder_and_name_gives_the_names(cli, tmp_path, editor):
    assert cli("--into", str(tmp_path / "mine"), "--name", "a, b,c,d") == artgen.EXIT_OK
    assert [name for name, _, _ in editor.accepts] == ["a", "b", "c", "d"]
    assert fake_bagi_ci.read_log(tmp_path / "calls.log")[0][3] == str(tmp_path / "mine")


def test_dry_run_lists_and_starts_no_editor(cli, capsys, editor):
    assert cli("--dry-run", exe=False) == artgen.EXIT_OK
    out = capsys.readouterr().out
    assert "wood_knock_1 <- generate/art/wood_knock_70.flac (wood knock, sfx)" in out and "accepted" not in out
    assert cli.launched == [] and editor.calls == []


def test_a_name_that_does_not_fit_is_a_refusal_before_the_editor(cli, capsys):
    for names in ("a,b", "a,b,c,d e", "a,a,b,c"):
        assert cli("--name", names) == artgen.EXIT_USAGE
    assert cli.launched == [] and "error:" in capsys.readouterr().err


@pytest.mark.parametrize("extra", [(), ("--dry-run",)], ids=["accept", "dry-run"])
def test_picks_that_cannot_share_a_run_are_refused_before_the_editor(cli, tmp_path, monkeypatch, capsys, extra):
    clash = fake_bagi_ci.make_source(tmp_path / "clash", [("sprite", "alpha", 1, 5), ("sprite", "beta", 1, 5)])
    monkeypatch.setenv(fake_bagi_ci.SOURCE_VARIABLE, str(clash))
    assert cli(*extra) == artgen.EXIT_USAGE
    assert cli.launched == [] and "have the same seed 5" in capsys.readouterr().err


def test_a_name_the_game_has_needs_replace(cli, game, editor):
    (game / "config").mkdir()
    (game / "config" / "TextureLibrary.xml").write_text('<TextureLibrary><sprites><sprite name="b"/></sprites></TextureLibrary>', encoding="utf-8")
    assert cli("--name", "a,b,c,d") == artgen.EXIT_USAGE and cli.launched == []
    assert cli("--name", "a,b,c,d", "--replace") == artgen.EXIT_OK
    assert [name for name, _, _ in editor.accepts] == ["a", "b", "c", "d"]


def test_derived_names_go_round_what_the_game_has(cli, game, editor):
    (game / "assets" / "artgen").mkdir(parents=True)
    (game / "assets" / "artgen" / "white_knight_1.png").write_bytes(b"x")
    assert cli() == artgen.EXIT_OK
    assert [name for name, _, _ in editor.accepts] == ["gem_1", "white_knight_2", "white_knight_3", "wood_knock_1"]


def test_without_exe_only_a_dry_run_goes_on(cli, tmp_path, capsys):
    assert cli(exe=False) == artgen.EXIT_USAGE
    assert "--exe" in capsys.readouterr().err and not (tmp_path / "calls.log").exists(), "nothing is downloaded before the refusal"


def test_a_failed_download_is_exit_1_and_a_refused_one_exit_2(cli, monkeypatch):
    monkeypatch.setenv(fake_bagi_ci.EXIT_VARIABLE, "1")
    assert cli() == artgen.EXIT_FAILED
    monkeypatch.setenv(fake_bagi_ci.EXIT_VARIABLE, "2")
    assert cli() == artgen.EXIT_USAGE
    assert cli.launched == []


def test_a_missing_bagi_ci_is_a_refusal_naming_it(cli, capsys):
    assert cli("--bagi-ci", "no-such-bagi-ci") == artgen.EXIT_USAGE
    assert "no-such-bagi-ci is not on PATH" in capsys.readouterr().err


def test_a_refusal_of_the_editor_is_exit_1_with_the_names_done(cli, editor, capsys):
    editor.fail_accept_of = "white_knight_1"
    assert cli() == artgen.EXIT_FAILED
    assert "accepted before (they stay in the app): gem_1" in capsys.readouterr().err


def test_a_folder_without_picks_is_a_refusal(cli, monkeypatch, tmp_path, capsys):
    monkeypatch.delenv(fake_bagi_ci.SOURCE_VARIABLE)
    assert cli() == artgen.EXIT_USAGE
    assert "holds no picked" in capsys.readouterr().err


# `launch_editor`

class FakeSession:
    instances = []
    run_mode = "Editor"
    app_root = None

    def __init__(self):
        self.events = []
        FakeSession.instances.append(self)

    def launch(self, exe, editor=False):
        self.events.append(("launch", exe, editor))
        return {"port": 1, "status": {"runMode": self.run_mode}}

    def call(self, method, params=None):
        return {"appRoot": str(self.app_root)}

    def quit(self):
        self.events.append("quit")

    def close(self):
        self.events.append("close")


@pytest.fixture
def session(monkeypatch, tmp_path, game):
    import bagi_session

    FakeSession.instances = []
    FakeSession.run_mode = "Editor"
    FakeSession.app_root = game
    monkeypatch.setattr(bagi_session, "AppSession", FakeSession)
    exe = tmp_path / "Game.exe"
    exe.write_bytes(b"x")
    return exe


def test_the_editor_starts_for_its_game_and_quits_at_the_end(session, game):
    with artgen_import.launch_editor(session, game) as editor:
        assert editor is FakeSession.instances[0]
    assert FakeSession.instances[0].events == [("launch", str(session.resolve()), True), "quit", "close"]


def test_an_error_in_the_block_closes_the_editor_without_asking_it_to_quit(session, game):
    with pytest.raises(RuntimeError):
        with artgen_import.launch_editor(session, game):
            raise RuntimeError("boom")
    assert FakeSession.instances[0].events[-1] == "close" and "quit" not in FakeSession.instances[0].events


def test_a_build_without_the_editor_is_refused(session, game):
    FakeSession.run_mode = "Play"
    with pytest.raises(artgen_picks.PicksRefused, match="has no editor"):
        with artgen_import.launch_editor(session, game):
            pytest.fail("the block must not run")
    assert FakeSession.instances[0].events[-1] == "close"


def test_an_editor_on_another_game_is_refused(session, game, tmp_path):
    FakeSession.app_root = tmp_path / "other"
    with pytest.raises(artgen_picks.PicksRefused, match="its own app"):
        with artgen_import.launch_editor(session, game):
            pytest.fail("the block must not run")


def test_a_missing_executable_is_refused(tmp_path, game):
    with pytest.raises(artgen_picks.PicksRefused, match="no app executable"):
        with artgen_import.launch_editor(tmp_path / "nope.exe", game):
            pytest.fail("the block must not run")


# Marked pictures of 3D models

@pytest.fixture
def marked(tmp_path, monkeypatch):
    return fake_bagi_ci.make_model_source(tmp_path / "marked", monkeypatch, [("chair", "a wooden chair"), ("lamp", "a brass lamp")])


def test_models_that_cannot_share_a_run_go_into_a_further_one(marked, editor):
    chair, lamp = artgen_picks.find(marked)
    other_preset = dataclasses.replace(lamp, preset_data={**lamp.preset_data, "prompt": "another"})
    same_seed = dataclasses.replace(lamp, seed=chair.seed)
    picks = [chair, other_preset, same_seed, lamp]
    assert [[index for index, _ in members] for _, members in artgen_import.groups_of(picks)] == [[0, 3], [1], [2]]
    artgen_import.import_picks(editor, picks, ["a", "b", "c", "d"])
    assert [[variant["seed"] for variant in run["variants"]] for run in editor.runs] == [[chair.seed, lamp.seed], [lamp.seed], [chair.seed]]
    assert [name for name, _, _ in editor.accepts] == ["a", "d", "b", "c"]


def test_accept_of_marked_pictures_hands_the_editor_the_models(cli, editor, marked, monkeypatch, capsys):
    monkeypatch.setenv(fake_bagi_ci.SOURCE_VARIABLE, str(marked))
    assert cli() == artgen.EXIT_OK
    lines = capsys.readouterr().out.splitlines()
    assert "chair <- generate/art/chair_5.png (a wooden chair, toy)" in lines
    assert "accepted lamp: assets/artgen/lamp.glb, 4 triangles" in lines
    picture_folder = Path(editor.accepts[0][2]["provenance"]).parent
    assert [(variant["kind"], Path(variant["path"]).name, Path(variant["provenance"])) for _, _, variant in editor.accepts] == [
        ("model", "chair_5.glb", picture_folder / "chair_5.artgen.json"), ("model", "lamp_6.glb", picture_folder / "lamp_6.artgen.json")]


def test_accept_takes_the_models_of_a_named_folder_and_refuses_a_missing_one_before_the_editor(cli, editor, marked, tmp_path, monkeypatch, capsys):
    monkeypatch.setenv(fake_bagi_ci.SOURCE_VARIABLE, str(marked))
    monkeypatch.setenv("BAGI_CI_HOME", str(tmp_path / "another machine"))
    assert cli() == artgen.EXIT_USAGE and cli.launched == []
    assert "not there" in capsys.readouterr().err
    models = marked.with_name(marked.name + "-models")
    assert cli("--models", str(models)) == artgen.EXIT_OK
    assert [Path(variant["path"]) for _, _, variant in editor.accepts] == [(models / "chair_5.glb").resolve(), (models / "lamp_6.glb").resolve()]
