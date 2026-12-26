"""ci_generate.py: the generation step of the CI pipeline, over the fake generator (the contract is its docstring)."""

import json
import os
import re
import socket
import subprocess
import sys
import threading
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_blender  # noqa: E402
import artgen_ci_models  # noqa: E402
import artgen_gpu_lock  # noqa: E402
import artgen_setup  # noqa: E402
import artgen_store  # noqa: E402
import ci_generate  # noqa: E402
import fake_blender  # noqa: E402
from artgen_generators import FakeGenerator, GenerationError, GeneratorState  # noqa: E402

PROGRESS_LINE = re.compile(r"^\[(\d+)/(\d+)\] ", re.MULTILINE)
SUBJECT = 'a "rook"; rm -rf x $HOME'


def write_preset(root, name, data):
    folder = root / "artgen" / "presets"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / f"{name}.json").write_text(json.dumps(data) if not isinstance(data, str) else data, encoding="utf-8")


@pytest.fixture
def game(tmp_path):
    root = tmp_path / "game"
    write_preset(root, "wood", {"preset": 1, "title": "Wood", "workflow": "sdxl_basic", "prompt": "{subject}, carved wood", "size": [64, 64]})
    write_preset(root, "paid", {"preset": 1, "title": "Paid", "provider": "gemini", "prompt": "{subject}"})
    write_preset(root, "broken", "{ not json")
    return root


@pytest.fixture(autouse=True)
def no_real_comfyui(monkeypatch):
    """A test never starts or stops a real ComfyUI, whatever this machine has installed; `comfyui` below puts its own in."""

    def refuse(*args, **kwargs):
        raise AssertionError("a test may not start or stop a real ComfyUI")

    monkeypatch.setattr(artgen_setup, "start", refuse)
    monkeypatch.setattr(artgen_setup, "stop", refuse)


@pytest.fixture
def subject(monkeypatch):
    monkeypatch.setenv(ci_generate.SUBJECT_ENV, "white knight")


def run(game, *extra, preset="wood", count="3"):
    return ci_generate.main(["--app-root", str(game), "--preset", preset, "--count", count, "--generator", "fake", *extra])


def out_of(game):
    return game / "artgen" / "out" / "ci"


def test_progress_lines_count_the_finished_images(game, subject, capsys):
    assert run(game, "--seed", "5") == ci_generate.EXIT_OK
    out = capsys.readouterr().out
    assert PROGRESS_LINE.findall(out) == [("1", "3"), ("2", "3"), ("3", "3")]
    assert re.search(r"^\[1/3\] white_knight_5\.png$", out, re.MULTILINE)
    assert out.splitlines()[-1] == "made 3 images, 3 pass their checks"
    assert sorted(path.name for path in out_of(game).glob("*.png")) == ["white_knight_5.png", "white_knight_6.png", "white_knight_7.png"]
    assert len(list(out_of(game).glob("*.artgen.json"))) == 3


def test_extra_images_grow_the_total_only(game, subject, capsys, monkeypatch):
    # Every image fails its check (a transparent picture with nothing drawn is no piece), so the preset's regenerate makes extras
    write_preset(game, "again", {"preset": 1, "title": "Again", "workflow": "sdxl_basic", "prompt": "{subject}", "size": [64, 64],
                                 "regenerate": {"extra": 2, "minPass": 2}})
    import artgen_service

    monkeypatch.setattr(artgen_service, "is_failing", lambda result: True)
    assert run(game, preset="again", count="2") == ci_generate.EXIT_OK
    pairs = [(int(k), int(n)) for k, n in PROGRESS_LINE.findall(capsys.readouterr().out)]
    assert pairs == [(1, 2), (2, 2), (3, 3), (4, 4)]
    assert all(0 < total and done <= total for done, total in pairs)


def test_the_subject_reaches_the_provenance_verbatim_from_a_subprocess(game, tmp_path):
    env = dict(os.environ, **{ci_generate.SUBJECT_ENV: SUBJECT})
    done = subprocess.run(
        [sys.executable, str(ARTGEN_DIR / "ci_generate.py"), "--app-root", str(game), "--preset", "wood", "--count", "1",
         "--seed", "1", "--generator", "fake"],
        env=env, capture_output=True, text=True, timeout=120,
    )
    assert done.returncode == 0, done.stderr
    provenance = json.loads(next(out_of(game).glob("*.artgen.json")).read_text(encoding="utf-8"))
    assert provenance["subject"] == SUBJECT


@pytest.mark.parametrize("value", [None, "", "   ", "two\nlines", "tab\there", "bell\x07", "x" * (ci_generate.MAX_SUBJECT + 1)])
def test_a_bad_subject_is_refused_and_writes_nothing(game, monkeypatch, capsys, value):
    monkeypatch.delenv(ci_generate.SUBJECT_ENV, raising=False)
    if value is not None:
        monkeypatch.setenv(ci_generate.SUBJECT_ENV, value)
    assert run(game) == ci_generate.EXIT_REFUSED
    assert capsys.readouterr().err.startswith("error: ") and not (game / "artgen" / "out").exists()


def test_a_subject_of_the_most_characters_is_taken(game, monkeypatch):
    monkeypatch.setenv(ci_generate.SUBJECT_ENV, "x" * ci_generate.MAX_SUBJECT)
    assert run(game, count="1") == ci_generate.EXIT_OK


def write_subject_file(tmp_path, content):
    path = tmp_path / "subject.txt"
    path.write_bytes(content if isinstance(content, bytes) else content.encode("utf-8"))
    return path


def provenance_of(game):
    return json.loads(next(out_of(game).glob("*.artgen.json")).read_text(encoding="utf-8"))


def test_the_subject_file_joins_title_and_body_into_one_line(game, tmp_path, monkeypatch):
    monkeypatch.delenv(ci_generate.SUBJECT_ENV, raising=False)
    path = write_subject_file(tmp_path, "\ufeffБелый конь\n\nс  длинной\tгривой,\r\nна лугу\n")
    assert run(game, "--subject-file", str(path), "--seed", "1", count="1") == ci_generate.EXIT_OK
    assert provenance_of(game)["subject"] == "Белый конь с длинной гривой, на лугу"


def test_a_title_alone_is_the_subject(game, tmp_path, monkeypatch):
    monkeypatch.delenv(ci_generate.SUBJECT_ENV, raising=False)
    path = write_subject_file(tmp_path, "white knight\n\n")
    assert run(game, "--subject-file", str(path), count="1") == ci_generate.EXIT_OK
    assert provenance_of(game)["subject"] == "white knight"


def test_the_file_wins_over_the_variable(game, subject, tmp_path):
    path = write_subject_file(tmp_path, "black queen")
    assert run(game, "--subject-file", str(path), count="1") == ci_generate.EXIT_OK
    assert provenance_of(game)["subject"] == "black queen"


def test_a_bad_variable_does_not_refuse_a_file_run(game, tmp_path, monkeypatch):
    monkeypatch.setenv(ci_generate.SUBJECT_ENV, "x" * (ci_generate.MAX_SUBJECT + 1))
    path = write_subject_file(tmp_path, "black queen")
    assert run(game, "--subject-file", str(path), count="1") == ci_generate.EXIT_OK


def test_the_subject_file_reaches_the_provenance_verbatim_from_a_subprocess(game, tmp_path):
    path = write_subject_file(tmp_path, SUBJECT + "\n\nbody")
    env = {key: value for key, value in os.environ.items() if key != ci_generate.SUBJECT_ENV}
    done = subprocess.run(
        [sys.executable, str(ARTGEN_DIR / "ci_generate.py"), "--app-root", str(game), "--preset", "wood", "--count", "1",
         "--seed", "1", "--generator", "fake", "--subject-file", str(path)],
        env=env, capture_output=True, text=True, timeout=120,
    )
    assert done.returncode == 0, done.stderr
    assert provenance_of(game)["subject"] == SUBJECT + " body"


@pytest.mark.parametrize("content", [
    b"", b"  \n\t\r\n ", b"\xef\xbb\xbf", b"caf\xe9", b"a\x00b", b"bell\x07", b"form\x0cfeed", b"esc\x1b[0m",
    b"x" * (ci_generate.MAX_FILE_BYTES + 1),
], ids=["empty", "whitespace", "bom-only", "not-utf8", "nul", "bell", "form-feed", "escape", "over-64-KiB"])
def test_a_bad_subject_file_is_refused_and_writes_nothing(game, tmp_path, capsys, content):
    path = write_subject_file(tmp_path, content)
    assert run(game, "--subject-file", str(path)) == ci_generate.EXIT_REFUSED
    assert capsys.readouterr().err.startswith("error: --subject-file ") and not (game / "artgen" / "out").exists()


def test_a_missing_subject_file_is_refused(game, tmp_path, capsys):
    assert run(game, "--subject-file", str(tmp_path / "none.txt")) == ci_generate.EXIT_REFUSED
    assert "cannot be read" in capsys.readouterr().err and not (game / "artgen" / "out").exists()


def test_a_file_of_the_most_bytes_is_taken(game, tmp_path):
    words = ("word " * ci_generate.MAX_FILE_BYTES).encode()[:ci_generate.MAX_FILE_BYTES]
    assert run(game, "--subject-file", str(write_subject_file(tmp_path, words)), count="1") == ci_generate.EXIT_OK


def test_a_text_of_the_most_characters_is_not_cut(game, tmp_path, capsys):
    text = "ab " * 166 + "ab"
    assert len(text) == ci_generate.MAX_FILE_SUBJECT
    assert run(game, "--subject-file", str(write_subject_file(tmp_path, text)), count="1") == ci_generate.EXIT_OK
    assert "subject cut" not in capsys.readouterr().out
    assert provenance_of(game)["subject"] == text


def test_a_longer_text_is_cut_at_the_last_space_and_says_so(game, tmp_path, capsys):
    text = "ab " * 166 + "abcd efgh"
    assert run(game, "--subject-file", str(write_subject_file(tmp_path, text)), count="1") == ci_generate.EXIT_OK
    out = capsys.readouterr().out
    cut = "ab " * 165 + "ab"
    assert provenance_of(game)["subject"] == cut and not cut.endswith(" ")
    line = f"subject cut: the text has {len(text)} characters, the first {len(cut)} are used"
    assert line in out.splitlines()
    assert not PROGRESS_LINE.search(line)


def test_a_space_at_the_limit_ends_the_cut_text(tmp_path):
    text = "x" * (ci_generate.MAX_FILE_SUBJECT - 1) + "y tail"
    subject, whole = ci_generate.subject_from_file(write_subject_file(tmp_path, text))
    assert subject == text[:ci_generate.MAX_FILE_SUBJECT] and whole == len(text)


def test_a_text_without_a_space_is_cut_hard(tmp_path):
    text = "x" * (ci_generate.MAX_FILE_SUBJECT + 40)
    subject, whole = ci_generate.subject_from_file(write_subject_file(tmp_path, text))
    assert subject == "x" * ci_generate.MAX_FILE_SUBJECT and whole == len(text)


@pytest.mark.parametrize("count", ["0", "65", "abc", "4; x", "", "-1", "2.5", " 4", "1e1", "٣"])
def test_a_bad_count_is_refused_and_writes_nothing(game, subject, capsys, count):
    assert run(game, count=count) == ci_generate.EXIT_REFUSED
    assert "--count" in capsys.readouterr().err and not (game / "artgen" / "out").exists()


@pytest.mark.parametrize("name", ["nope", "../wood", "wo od", "broken", ""])
def test_an_unknown_or_broken_preset_is_refused(game, subject, capsys, name):
    assert run(game, preset=name) == ci_generate.EXIT_REFUSED
    assert capsys.readouterr().err.startswith("error: ") and not (game / "artgen" / "out").exists()


def test_a_paid_preset_is_refused_even_on_the_fake_generator(game, subject, capsys):
    assert run(game, preset="paid") == ci_generate.EXIT_REFUSED
    assert "paid provider cannot run from the CI" in capsys.readouterr().err
    assert not (game / "artgen" / "out").exists()


def test_the_engine_starter_for_gemini_is_paid_too(game, subject, capsys):
    assert run(game, preset="sprite_gemini") == ci_generate.EXIT_REFUSED
    assert "paid" in capsys.readouterr().err


def test_a_folder_that_holds_files_is_refused(game, subject, tmp_path, capsys):
    folder = tmp_path / "taken"
    folder.mkdir()
    (folder / "earlier.png").write_bytes(b"x")
    assert run(game, "--out", str(folder)) == ci_generate.EXIT_REFUSED
    assert "not empty" in capsys.readouterr().err
    assert [path.name for path in folder.iterdir()] == ["earlier.png"]
    empty = tmp_path / "empty"
    empty.mkdir()
    assert run(game, "--out", str(empty)) == ci_generate.EXIT_OK
    assert run(game, "--out", str(empty)) == ci_generate.EXIT_REFUSED


def test_a_second_run_in_the_default_folder_is_refused(game, subject):
    assert run(game, count="1") == ci_generate.EXIT_OK
    assert run(game, count="1") == ci_generate.EXIT_REFUSED


LOCAL = "http://127.0.0.1:8188"


class Machine:
    """A ComfyUI that is a state, an install root and a record of what the job did to it; no process, no network."""

    def __init__(self, root, state, url=LOCAL, start_error=None, start_leaves_pid_file=False, ready_after_start=True):
        self.root = root
        self.state = state
        self.url = url
        self.start_error = start_error
        self.start_leaves_pid_file = start_leaves_pid_file
        self.ready_after_start = ready_after_start
        self.calls = []
        self.start_kwargs = []

    def status(self, args):
        return ci_generate.ComfyUIProbe(self.state, f"fake {self.state}", self.url, self.root)

    def start(self, root, url, **kwargs):
        self.calls.append(("start", root, url))
        self.start_kwargs.append(kwargs)
        if self.start_error:
            if self.start_leaves_pid_file:
                write_pid_file(root)
            raise artgen_setup.SetupError(self.start_error)
        write_pid_file(root)
        self.state = GeneratorState.READY if self.ready_after_start else GeneratorState.NOT_INSTALLED
        return 4242

    def stop(self, root, **kwargs):
        self.calls.append(("stop", root))
        return True


def write_pid_file(root):
    root.mkdir(parents=True, exist_ok=True)
    (root / artgen_setup.PID_FILE).write_text(json.dumps({"pid": 4242, "url": LOCAL}) + "\n", encoding="utf-8")


class Interrupted(FakeGenerator):
    def render(self, job, seed, on_progress=None, cancel=None):
        raise KeyboardInterrupt


@pytest.fixture
def comfyui(game, subject, tmp_path, monkeypatch):
    """The `comfyui` generator of a run is a fake one, and the machine's ComfyUI is `Machine`: a test never starts a process."""
    machine = Machine(tmp_path / "ComfyUI", GeneratorState.NOT_RUNNING)
    monkeypatch.setattr(ci_generate, "comfyui_status", machine.status)
    monkeypatch.setattr(artgen_setup, "start", machine.start)
    monkeypatch.setattr(artgen_setup, "stop", machine.stop)
    monkeypatch.setattr(artgen_setup, "keep", lambda root: machine.calls.append(("keep", root)))
    monkeypatch.setattr(artgen_setup, "_ours", lambda root, pid: pid == 4242)
    monkeypatch.setattr(artgen_setup.LocalSetup, "_context", lambda self: (None, self.root))
    generator = FakeGenerator()
    monkeypatch.setattr(ci_generate.artgen, "generator_for", lambda args, provider: generator)
    machine.generator = generator
    return machine


class Flaky(FakeGenerator):
    """Fails the calls whose number (from 1) is in `broken`."""

    def __init__(self, broken):
        super().__init__()
        self.broken = broken
        self.calls = 0

    def render(self, job, seed, on_progress=None, cancel=None):
        self.calls += 1
        if self.calls in self.broken:
            raise GenerationError("no output")
        return super().render(job, seed, on_progress, cancel)


def run_flaky(game, monkeypatch, broken, count="6"):
    generator = Flaky(broken)
    monkeypatch.setattr(ci_generate.artgen, "generator_for", lambda args, provider: generator)
    return run(game, "--seed", "10", count=count), generator


def test_a_picture_that_fails_once_is_made_again(game, subject, monkeypatch, capsys):
    code, generator = run_flaky(game, monkeypatch, {2}, count="3")
    assert code == ci_generate.EXIT_OK and generator.seeds == [10, 11, 12]
    captured = capsys.readouterr()
    assert PROGRESS_LINE.findall(captured.out) == [("1", "3"), ("2", "3"), ("3", "3")]
    assert "seed 11 failed, trying again" in captured.err


def test_a_picture_that_keeps_failing_is_left_out_and_the_rest_is_made(game, subject, monkeypatch, capsys):
    code, generator = run_flaky(game, monkeypatch, {2, 3}, count="3")
    assert code == ci_generate.EXIT_OK and generator.seeds == [10, 12]
    captured = capsys.readouterr()
    assert "made 2 images, 2 pass their checks, 1 left out after errors" in captured.out
    assert "seed 11 is left out" in captured.err


def test_a_broken_generator_ends_the_run_early_and_hands_on_what_it_made(game, subject, monkeypatch, capsys):
    code, generator = run_flaky(game, monkeypatch, set(range(3, 100)))
    assert code == ci_generate.EXIT_OK and generator.seeds == [10, 11]
    assert generator.calls == 2 + ci_generate.ATTEMPTS * ci_generate.MAX_LOST_IN_A_ROW
    assert "handing on what it made, 2 of 6 planned" in capsys.readouterr().out


def test_a_run_that_made_nothing_fails(game, subject, monkeypatch):
    code, _ = run_flaky(game, monkeypatch, set(range(1, 100)))
    assert code == ci_generate.EXIT_FAILED


def run_comfyui(game, *extra, preset="wood", count="2"):
    return ci_generate.main(["--app-root", str(game), "--preset", preset, "--count", count, *extra])


def test_a_comfyui_that_is_down_is_started_for_the_run_and_stopped_after(game, comfyui, capsys):
    assert run_comfyui(game) == ci_generate.EXIT_OK
    assert comfyui.calls == [("start", comfyui.root, LOCAL), ("stop", comfyui.root)]
    out = capsys.readouterr().out
    assert PROGRESS_LINE.findall(out) == [("1", "2"), ("2", "2")]  # the two lines about ComfyUI are no progress
    assert "started it" in out and "stopped the ComfyUI this job started" in out


def test_a_failed_generation_still_stops_what_the_run_started(game, comfyui):
    comfyui.generator.fail = "the graph failed"
    assert run_comfyui(game) == ci_generate.EXIT_FAILED
    assert comfyui.calls[-1] == ("stop", comfyui.root)


def test_a_cancelled_run_still_stops_what_it_started(game, comfyui, monkeypatch):
    monkeypatch.setattr(ci_generate.artgen, "generator_for", lambda args, provider: Interrupted())
    assert run_comfyui(game) == ci_generate.EXIT_CANCELLED
    assert comfyui.calls[-1] == ("stop", comfyui.root)


def test_an_interrupt_while_ComfyUI_starts_stops_it_too(game, comfyui, monkeypatch):
    def interrupted(root, url, **kwargs):
        write_pid_file(root)
        raise KeyboardInterrupt

    monkeypatch.setattr(artgen_setup, "start", interrupted)
    assert run_comfyui(game) == ci_generate.EXIT_CANCELLED
    assert comfyui.calls == [("stop", comfyui.root)]


def test_a_leftover_of_ours_is_used_and_stopped_after(game, comfyui, capsys):
    comfyui.state = GeneratorState.READY
    write_pid_file(comfyui.root)
    assert run_comfyui(game) == ci_generate.EXIT_OK
    assert comfyui.calls == [("stop", comfyui.root)]
    assert "earlier job" in capsys.readouterr().out


def test_a_comfyui_started_by_hand_is_used_and_left_running(game, comfyui):
    comfyui.state = GeneratorState.READY
    assert run_comfyui(game) == ci_generate.EXIT_OK
    assert comfyui.calls == []
    assert len(list(out_of(game).glob("*.png"))) == 2


def test_a_pid_file_that_is_not_a_comfyui_any_more_is_not_ours(game, comfyui, monkeypatch):
    comfyui.state = GeneratorState.READY
    write_pid_file(comfyui.root)
    monkeypatch.setattr(artgen_setup, "_ours", lambda root, pid: False)
    assert run_comfyui(game) == ci_generate.EXIT_OK
    assert comfyui.calls == []


def test_keep_comfyui_leaves_what_the_run_started(game, comfyui, capsys):
    assert run_comfyui(game, "--keep-comfyui") == ci_generate.EXIT_OK
    assert comfyui.calls == [("start", comfyui.root, LOCAL), ("keep", comfyui.root)]  # keep: a lease on it ends too
    assert "left running" in capsys.readouterr().out


def test_keep_comfyui_leaves_a_leftover_too(game, comfyui):
    comfyui.state = GeneratorState.READY
    write_pid_file(comfyui.root)
    assert run_comfyui(game, "--keep-comfyui") == ci_generate.EXIT_OK
    assert comfyui.calls == [("keep", comfyui.root)]


def test_a_job_never_arms_a_lease_and_keeps_none_of_a_comfyui_it_did_not_start(game, comfyui):
    assert run_comfyui(game) == ci_generate.EXIT_OK
    assert ("keep", comfyui.root) not in comfyui.calls and comfyui.start_kwargs == [{}]  # no auto_stop
    comfyui.calls.clear()
    comfyui.state = GeneratorState.READY
    (comfyui.root / artgen_setup.PID_FILE).unlink()  # the first run's: this one is by hand
    assert run_comfyui(game, "--keep-comfyui", "--out", str(game / "second")) == ci_generate.EXIT_OK
    assert comfyui.calls == []  # one started by hand is not ours: no keep either


def test_a_comfyui_that_is_not_installed_is_never_started_or_installed(game, comfyui, capsys):
    comfyui.state = GeneratorState.NOT_INSTALLED
    assert run_comfyui(game) == ci_generate.EXIT_FAILED
    err = capsys.readouterr().err
    assert "not installed" in err and "labelled comfyui" in err
    assert comfyui.calls == [] and not (game / "artgen" / "out").exists()


def test_a_remote_url_is_never_started_or_stopped(game, comfyui, capsys):
    comfyui.url = "http://render-box:8188"
    assert run_comfyui(game, "--url", comfyui.url) == ci_generate.EXIT_FAILED
    assert "render-box" in capsys.readouterr().err
    assert comfyui.calls == []


def test_a_start_that_fails_exits_1_with_its_reason_and_stops_nothing(game, comfyui, capsys):
    comfyui.start_error = "ComfyUI exited with 1 while starting: out of memory (log D:/ComfyUI/artgen-comfyui.log)"
    assert run_comfyui(game) == ci_generate.EXIT_FAILED
    err = capsys.readouterr().err
    assert "out of memory" in err and "artgen-comfyui.log" in err
    assert [call[0] for call in comfyui.calls] == ["start"] and not (game / "artgen" / "out").exists()


def test_a_start_that_times_out_stops_the_process_it_left(game, comfyui):
    comfyui.start_error = "ComfyUI (pid 4242) does not answer after 180 s"
    comfyui.start_leaves_pid_file = True
    assert run_comfyui(game) == ci_generate.EXIT_FAILED
    assert [call[0] for call in comfyui.calls] == ["start", "stop"]


def test_a_started_comfyui_that_lacks_a_model_stops_and_exits_1(game, comfyui, capsys):
    comfyui.ready_after_start = False
    assert run_comfyui(game) == ci_generate.EXIT_FAILED
    assert "not installed or lacks a model" in capsys.readouterr().err
    assert comfyui.calls[-1] == ("stop", comfyui.root)


def test_the_fake_generator_never_looks_at_comfyui(game, comfyui):
    comfyui.state = GeneratorState.NOT_INSTALLED
    assert run(game, count="1") == ci_generate.EXIT_OK
    assert comfyui.calls == []


@pytest.fixture
def silent_machine(tmp_path, monkeypatch):
    """The real status over a closed port and an install root of the test's own: what `comfyui_status` makes of them."""
    root = tmp_path / "ComfyUI"
    monkeypatch.setattr(artgen_setup, "default_root", lambda settings_path=None: root)
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    return root, f"http://127.0.0.1:{port}"


def test_the_real_status_of_a_missing_install_is_not_installed(game, subject, silent_machine, capsys):
    root, url = silent_machine
    assert ci_generate.main(["--app-root", str(game), "--preset", "wood", "--count", "1", "--url", url]) == ci_generate.EXIT_FAILED
    assert "not installed" in capsys.readouterr().err


def test_the_real_status_of_an_installed_comfyui_that_is_down_asks_for_a_start(game, subject, silent_machine, monkeypatch, capsys):
    root, url = silent_machine
    (root / "ComfyUI").mkdir(parents=True)
    (root / "ComfyUI" / "main.py").write_text("", encoding="utf-8")
    started = []

    def refuse(started_root, started_url, **kwargs):
        started.append((started_root, started_url))
        raise artgen_setup.SetupError("no window for a test")

    monkeypatch.setattr(artgen_setup, "start", refuse)
    assert ci_generate.main(["--app-root", str(game), "--preset", "wood", "--count", "1", "--url", url]) == ci_generate.EXIT_FAILED
    assert started == [(root, url)] and "no window for a test" in capsys.readouterr().err


def listed(tmp_path, *lines):
    file = tmp_path / "subject.txt"
    file.write_text("\n".join(["The pieces", "", "subjects:", *lines]), encoding="utf-8")
    return str(file)


def records(game):
    return [json.loads(path.read_text(encoding="utf-8")) for path in sorted(out_of(game).glob("*.artgen.json"))]


def test_a_list_of_objects_makes_the_count_of_each_under_its_name(game, tmp_path, capsys):
    write_preset(game, "stone", {"preset": 1, "title": "Stone", "workflow": "sdxl_basic", "prompt": "{subject}, stone", "size": [64, 64]})
    sketches = game / "artgen" / "sketches"
    sketches.mkdir(parents=True)
    (sketches / "plane.png").write_bytes(b"\x89PNG\r\n\x1a\nsketch")
    file = listed(tmp_path, "- bomb: a round bomb", "# not yet: rocket", "plane [stone]:  a toy   plane")
    assert run(game, "--subject-file", file, "--seed", "5", count="20") == ci_generate.EXIT_OK
    found = PROGRESS_LINE.findall(capsys.readouterr().out)
    assert [int(done) for done, _ in found] == list(range(1, 41)) and {total for _, total in found} == {"40"}
    made = records(game)
    assert sorted(path.name for path in out_of(game).glob("*.png")) == sorted(
        [f"bomb_{seed}.png" for seed in range(5, 25)] + [f"plane_{seed}.png" for seed in range(25, 45)])
    bombs = [record for record in made if record["subject"] == "a round bomb"]
    planes = [record for record in made if record["subject"] == "a toy plane"]
    assert len(bombs) == 20 and all(record["preset"] == "wood" and "reference" not in record for record in bombs)
    assert len(planes) == 20 and all(record["preset"] == "stone" for record in planes)
    assert {record["name"] for record in bombs} == {"bomb"} and {record["name"] for record in planes} == {"plane"}
    assert all(record["reference"]["mode"] == "structure" and record["reference"]["image"] == "artgen/sketches/plane.png" for record in planes)


def test_a_count_above_one_service_run_is_split(game, subject):
    assert run(game, "--seed", "1", count="40") == ci_generate.EXIT_OK
    assert sorted(record["seed"] for record in records(game)) == list(range(1, 41))


@pytest.mark.parametrize("lines, message", [
    ([], "no object"),
    (["bomb"], "name: text"),
    (["bomb: a", "Bomb: b"], "twice"),
    (["bomb [no_such]: a"], "no_such"),
    (["bomb [paid]: a"], "paid"),
])
def test_a_bad_list_is_refused_and_writes_nothing(game, tmp_path, capsys, lines, message):
    assert run(game, "--subject-file", listed(tmp_path, *lines)) == ci_generate.EXIT_REFUSED
    assert message in capsys.readouterr().err and not (game / "artgen" / "out").exists()


def test_a_list_of_more_pictures_than_a_run_holds_is_refused(game, tmp_path, capsys):
    file = listed(tmp_path, *[f"o{index}: thing" for index in range(8)])
    assert run(game, "--subject-file", file, count="64") == ci_generate.EXIT_REFUSED
    assert "500" in capsys.readouterr().err


# --- 3D models


@pytest.fixture
def toys(game, monkeypatch):
    """The game with a model preset too, on the run 12 of the CI."""
    write_preset(game, "toy", {"preset": 1, "workflow": "trellis2_model", "prompt": "{subject}", "cleanup": {}})
    monkeypatch.setenv(artgen_store.RUN_ENV, "12")
    return game


@pytest.fixture
def blender(tmp_path, monkeypatch):
    """`blender(**behaviour)` puts a stand-in in the place of this machine's Blender."""

    def put(**behaviour):
        made = fake_blender.install(tmp_path / "blender", **behaviour)
        monkeypatch.setattr(artgen_blender, "find_blender", lambda explicit=None: explicit or made.program)
        return made

    return put


def store_of():
    return artgen_store.root() / "game" / "12"


def names_of(folder):
    return sorted(path.name for path in folder.iterdir())


def test_a_model_run_leaves_the_store_and_the_three_folders(toys, subject, blender, capsys):
    blender()
    assert run(toys, "--seed", "5", preset="toy", count="2") == ci_generate.EXIT_OK
    models = ["white_knight_5.artgen.json", "white_knight_5.glb", "white_knight_6.artgen.json", "white_knight_6.glb"]
    assert names_of(store_of()) == models  # no raw file: both cleanups passed
    out = out_of(toys)
    assert names_of(out) == ["white_knight_5.artgen.json", "white_knight_5.png", "white_knight_6.artgen.json", "white_knight_6.png"]
    assert names_of(artgen_ci_models.scene_folder(out)) == ["models.blend"]
    assert names_of(artgen_ci_models.models_folder(out)) == models
    record = json.loads((out / "white_knight_5.artgen.json").read_text(encoding="utf-8"))
    assert record["modelFile"]["path"] == "game/12/white_knight_5.glb" and record["subject"] == "white knight"
    said = capsys.readouterr().out
    assert PROGRESS_LINE.findall(said) == [("1", "2"), ("2", "2")]  # the generation's only
    assert "pictures: [1/2] white_knight_5: 4 triangles" in said.splitlines()
    assert "scene: [2/2] white_knight_6" in said.splitlines()
    assert "made 2 images, 2 pass their checks" in said.splitlines()


def test_a_failed_cleanup_keeps_its_raw_file_in_the_store_only(toys, subject, blender):
    blender(bad_clean=["white_knight_5"])
    assert run(toys, "--seed", "5", preset="toy", count="2") == ci_generate.EXIT_OK
    assert [path.name for path in store_of().glob("*.raw.glb")] == ["white_knight_5.raw.glb"]
    assert not list(artgen_ci_models.models_folder(out_of(toys)).glob("*.raw.glb"))


class Breaks(FakeGenerator):
    """Makes one file, then raises `error` for every other."""

    def __init__(self, error):
        super().__init__()
        self.error = error

    def render(self, job, seed, on_progress=None, cancel=None):
        if self.seeds:
            raise self.error
        return super().render(job, seed, on_progress, cancel)


@pytest.mark.parametrize("error, code, handed_on", [
    (KeyboardInterrupt(), ci_generate.EXIT_CANCELLED, False),
    (GenerationError("no output"), ci_generate.EXIT_OK, True),
], ids=["cancelled", "ended-early"])
def test_raw_files_go_however_the_generation_ends(toys, subject, blender, monkeypatch, error, code, handed_on):
    blender()
    generator = Breaks(error)
    monkeypatch.setattr(ci_generate.artgen, "generator_for", lambda args, provider: generator)
    assert run(toys, "--seed", "5", preset="toy", count="4") == code
    assert names_of(store_of()) == ["white_knight_5.artgen.json", "white_knight_5.glb"]
    assert out_of(toys).exists() == handed_on


def test_blender_gets_the_models_after_comfyui_is_taken_down(toys, comfyui, blender, monkeypatch):
    blender()
    before, hand_on = [], artgen_ci_models.hand_on

    def watched(*args):
        before.extend(call[0] for call in comfyui.calls)
        return hand_on(*args)

    monkeypatch.setattr(artgen_ci_models, "hand_on", watched)
    assert run_comfyui(toys, preset="toy", count="1") == ci_generate.EXIT_OK
    assert before == ["start", "stop"]


def test_a_list_of_models_is_made_under_their_names(toys, tmp_path, blender):
    stand_in = blender()
    file = listed(tmp_path, "- cup: a cup", "- lamp: a lamp")
    assert run(toys, "--subject-file", file, "--seed", "5", preset="toy", count="2") == ci_generate.EXIT_OK
    models = ["cup_5.glb", "cup_6.glb", "lamp_7.glb", "lamp_8.glb"]
    assert sorted(path.name for path in artgen_ci_models.models_folder(out_of(toys)).glob("*.glb")) == models
    assert sorted(path.stem for path in out_of(toys).glob("*.png")) == [Path(name).stem for name in models]
    assert ("blender_scene.py", models) in stand_in.runs()


def test_a_model_run_without_one_picture_fails_and_keeps_the_models(toys, subject, blender, capsys):
    blender(bad_views=["white_knight_5"])
    assert run(toys, "--seed", "5", preset="toy", count="1") == ci_generate.EXIT_FAILED
    assert "holds no mesh" in capsys.readouterr().err
    assert (store_of() / "white_knight_5.glb").is_file()


@pytest.mark.parametrize("case, message", [
    ("mixed", "not both"), ("no-blender", "Blender"), ("scene", "not empty"), ("models", "not empty"),
])
def test_a_model_run_that_cannot_hand_on_is_refused_before_anything(toys, tmp_path, blender, monkeypatch, capsys, case, message):
    stand_in = blender()
    extra = []
    if case == "mixed":
        extra = ["--subject-file", listed(tmp_path, "- cup: a cup", "- card [wood]: a card")]
    else:
        monkeypatch.setenv(ci_generate.SUBJECT_ENV, "cup")
    if case == "no-blender":
        monkeypatch.setattr(artgen_blender, "find_blender", lambda explicit=None: None)
    taken = None
    if case in ("scene", "models"):
        taken = {"scene": artgen_ci_models.scene_folder, "models": artgen_ci_models.models_folder}[case](out_of(toys))
        taken.mkdir(parents=True)
        (taken / "earlier").write_bytes(b"x")
    assert run(toys, *extra, preset="toy") == ci_generate.EXIT_REFUSED
    assert message in capsys.readouterr().err
    assert not out_of(toys).exists() and not artgen_store.root().exists() and stand_in.runs() == []


@pytest.mark.parametrize("has_model_preset", [True, False])
def test_a_picture_run_says_none_only_where_the_pipeline_declares_models(game, subject, has_model_preset):
    if has_model_preset:
        write_preset(game, "toy", {"preset": 1, "workflow": "trellis2_model", "prompt": "{subject}"})
    assert run(game, count="1") == ci_generate.EXIT_OK
    out = out_of(game)
    beside = [artgen_ci_models.scene_folder(out), artgen_ci_models.models_folder(out)]
    assert names_of(out.parent) == (["ci", "ci-models", "ci-scene"] if has_model_preset else ["ci"])
    assert all(names_of(folder) == ["none.txt"] for folder in beside if folder.exists())
    assert not artgen_store.root().exists()


# --- one job per GPU, and the cancel of a run


@pytest.fixture
def busy_gpu():
    """The GPU's lock, held as another job of this machine holds it."""
    lock = artgen_gpu_lock.FileLock(artgen_gpu_lock.gpu_lock_path())
    assert lock.try_acquire()
    yield lock
    lock.release()


def test_a_second_process_says_it_waits_and_runs_once_the_gpu_is_free(game, subject, busy_gpu):
    command = [sys.executable, str(ARTGEN_DIR / "ci_generate.py"), "--app-root", str(game), "--preset", "wood", "--count", "1",
               "--generator", "fake"]
    job = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    watchdog = threading.Timer(120, job.kill)  # a job that never says a line must not hang the suite
    watchdog.start()
    try:
        assert job.stdout.readline().strip() == ci_generate.WAITING_LINE
        assert not PROGRESS_LINE.match(ci_generate.WAITING_LINE)
        assert job.poll() is None and not (game / "artgen" / "out").exists()
        busy_gpu.release()
        out, err = job.communicate(timeout=120)
    finally:
        watchdog.cancel()
        job.kill()
        job.wait()
    assert job.returncode == ci_generate.EXIT_OK, err
    assert PROGRESS_LINE.findall(out) == [("1", "1")]


def test_a_refusal_never_waits(game, subject, busy_gpu, capsys):
    assert run(game, preset="nope") == ci_generate.EXIT_REFUSED
    assert ci_generate.WAITING_LINE not in capsys.readouterr().out


def test_a_folder_filled_while_the_run_waited_is_refused(game, subject, busy_gpu, capsys):
    def other_job():
        out_of(game).mkdir(parents=True)
        (out_of(game) / "earlier.png").write_bytes(b"x")
        busy_gpu.release()

    timer = threading.Timer(0.3, other_job)
    timer.start()
    try:
        assert run(game) == ci_generate.EXIT_REFUSED
    finally:
        timer.join()
    assert "not empty" in capsys.readouterr().err and [path.name for path in out_of(game).iterdir()] == ["earlier.png"]


def test_a_cancel_file_ends_a_waiting_run(game, subject, busy_gpu, tmp_path, capsys):
    stop = tmp_path / "stop"
    timer = threading.Timer(0.3, stop.touch)
    timer.start()
    try:
        assert run(game, "--cancel-file", str(stop)) == ci_generate.EXIT_CANCELLED
    finally:
        timer.join()
    captured = capsys.readouterr()
    assert captured.out.splitlines() == [ci_generate.WAITING_LINE] and "cancelled" in captured.err
    assert not (game / "artgen" / "out").exists()


def test_a_cancel_file_stops_a_generation_and_keeps_what_was_made(game, subject, tmp_path, monkeypatch):
    stop = tmp_path / "stop"

    class Slowed(FakeGenerator):
        """The cancel comes while the second picture is on its way."""

        def render(self, job, seed, on_progress=None, cancel=None):
            if self.seeds:
                stop.touch()
            return super().render(job, seed, on_progress, cancel)

    generator = Slowed()
    monkeypatch.setattr(ci_generate.artgen, "generator_for", lambda args, provider: generator)
    assert run(game, "--cancel-file", str(stop), "--seed", "5") == ci_generate.EXIT_CANCELLED
    assert [path.name for path in out_of(game).glob("*.png")] == ["white_knight_5.png"]
    assert not artgen_gpu_lock.is_held(artgen_gpu_lock.gpu_lock_path())


def test_a_cancel_while_comfyui_starts_makes_nothing_and_stops_it(game, comfyui, tmp_path, monkeypatch):
    stop = tmp_path / "stop"

    def start(root, url, **kwargs):
        stop.touch()
        return comfyui.start(root, url, **kwargs)

    monkeypatch.setattr(artgen_setup, "start", start)
    assert run_comfyui(game, "--cancel-file", str(stop)) == ci_generate.EXIT_CANCELLED
    assert [call[0] for call in comfyui.calls] == ["start", "stop"] and comfyui.generator.seeds == []


def test_the_gpu_is_held_from_before_comfyui_starts_until_it_is_down(game, comfyui, monkeypatch):
    held = []

    def watched(name, call):
        def seen(*args, **kwargs):
            held.append((name, artgen_gpu_lock.is_held(artgen_gpu_lock.gpu_lock_path())))
            return call(*args, **kwargs)

        monkeypatch.setattr(artgen_setup, name, seen)

    watched("start", comfyui.start)
    watched("stop", comfyui.stop)
    assert run_comfyui(game) == ci_generate.EXIT_OK
    assert held == [("start", True), ("stop", True)]
    assert not artgen_gpu_lock.is_held(artgen_gpu_lock.gpu_lock_path())


def test_the_gpu_is_still_held_while_blender_works_on_the_models(toys, subject, blender, monkeypatch):
    blender()
    held, hand_on = [], artgen_ci_models.hand_on

    def watched(*args):
        held.append(artgen_gpu_lock.is_held(artgen_gpu_lock.gpu_lock_path()))
        return hand_on(*args)

    monkeypatch.setattr(artgen_ci_models, "hand_on", watched)
    assert run(toys, preset="toy", count="1") == ci_generate.EXIT_OK
    assert held == [True]


@pytest.mark.parametrize("script", ["blender_views.py", "blender_scene.py"])
def test_a_cancel_file_stops_the_blender_work_of_a_model_run(toys, subject, blender, tmp_path, monkeypatch, script):
    stand_in = blender()
    stop = tmp_path / "stop"
    hand_on = artgen_ci_models.hand_on

    def watched(store, pictures, program, tell_picture, tell_scene):
        def cancelling(tell):
            def said(line):
                stop.touch()
                tell(line)

            return said

        if script == "blender_views.py":
            return hand_on(store, pictures, program, cancelling(tell_picture), tell_scene)
        return hand_on(store, pictures, program, tell_picture, cancelling(tell_scene))

    monkeypatch.setattr(artgen_ci_models, "hand_on", watched)
    assert run(toys, "--cancel-file", str(stop), preset="toy", count="2") == ci_generate.EXIT_CANCELLED
    assert script in [name for name, _ in stand_in.runs()]
    assert not artgen_ci_models.models_folder(out_of(toys)).exists()


def test_the_named_blender_is_the_one_a_model_run_uses(toys, subject, tmp_path, monkeypatch):
    # No Blender of this machine: only `--blender` names one
    monkeypatch.setattr(artgen_blender, "_local_setting", lambda: None)
    monkeypatch.setattr(artgen_blender.shutil, "which", lambda name: None)
    monkeypatch.setattr(artgen_blender, "standard_places", lambda: [])
    stand_in = fake_blender.install(tmp_path / "named")
    assert run(toys, preset="toy", count="1") == ci_generate.EXIT_REFUSED
    assert run(toys, "--blender", stand_in.program, preset="toy", count="1") == ci_generate.EXIT_OK
    assert {name for name, _ in stand_in.runs()} == {"blender_clean.py", "blender_views.py", "blender_scene.py"}
