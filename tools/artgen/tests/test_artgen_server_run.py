"""artgen_server_run.py: the queue of the generation service, over ci_generate.py with the fake generator in a child process."""

import json
import os
import subprocess
import sys
import time
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_gpu_lock  # noqa: E402
import artgen_server_orders as orders  # noqa: E402
import artgen_server_run as server_run  # noqa: E402
import ci_generate  # noqa: E402
import fake_blender  # noqa: E402
from test_artgen_server_orders import order_text, source_order, submission  # noqa: E402

DEADLINE_SECONDS = 60
# kMaxArtGenGpuProvenanceBytes of ArtGenGpuWire.h: the client drops a longer record, and then the file
MAX_PROVENANCE_BYTES = 16 * 1024


def script(tmp_path, body):
    """A stand-in for ci_generate.py."""
    path = tmp_path / "stand_in.py"
    path.write_text(f"import sys\nsys.path.insert(0, {str(ARTGEN_DIR)!r})\n{body}\n", encoding="utf-8")
    return path


@pytest.fixture
def store(tmp_path):
    return orders.OrderStore(tmp_path / "data")


@pytest.fixture
def start(store):
    runners = []

    def start(**settings):
        settings = {"generator": "fake", "poll_s": 0.02, **settings}
        runner = server_run.Runner(store, **settings)
        runners.append(runner)
        runner.start()
        return runner

    yield start
    for runner in runners:
        runner.stop()


@pytest.fixture
def held_gpu():
    lock = artgen_gpu_lock.FileLock(artgen_gpu_lock.gpu_lock_path())
    assert lock.try_acquire()
    yield lock
    lock.release()


def submit(store, text=None, key="k1", count=2):
    return store.submit("mac", submission(key=key, count=count, **({"order": text} if text else {})))


def until(condition):
    deadline = time.monotonic() + DEADLINE_SECONDS
    while not (found := condition()):
        assert time.monotonic() < deadline, "it never happened"
        time.sleep(0.02)
    return found


def ended(store, order_id):
    return until(lambda: (view := store.view(order_id))["state"] not in orders.OPEN_STATES and view)


def log_of(store, order_id, run=1):
    return (store.folder_of(order_id) / f"run-{run}" / server_run.LOG_FILE).read_text(encoding="utf-8")


def alive(pid):
    if os.name == "nt":  # there `os.kill(pid, 0)` sends a Ctrl+C event
        listed = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/NH"], capture_output=True, text=True, check=True).stdout
        return str(pid) in listed.split()
    try:
        os.kill(pid, 0)
    except OSError:
        return False
    return True


def check_files(store, order_id, view, suffixes):
    assert view["state"] == "done", log_of(store, order_id)
    assert sorted((row["artifact"], Path(row["name"]).suffix) for row in view["files"]) == sorted(suffixes)
    for row in view["files"]:
        assert type(row["provenance"]["seed"]) is int
        assert len(json.dumps(row["provenance"], separators=(",", ":")).encode("utf-8")) <= MAX_PROVENANCE_BYTES
        assert store.file_path(order_id, row["n"]).stat().st_size == row["size"]


@pytest.mark.parametrize("preset, suffix", [("sprite", ".png"), ("sfx", ".flac")])
def test_a_picture_and_a_sound_end_done_with_their_files(store, start, preset, suffix):
    order_id = submit(store, order_text(preset=preset))
    start()
    view = ended(store, order_id)
    check_files(store, order_id, view, [("art", suffix)] * 2)
    assert "note" not in view and "percent" not in view
    assert view["files"][0]["provenance"]["app"] == "chess"


@pytest.mark.parametrize("text", [order_text(preset="model"), source_order()], ids=["from text", "from a picture"])
def test_a_model_ends_done_with_the_model_and_its_picture(store, start, tmp_path, text):
    order_id = submit(store, text, count=1)
    start(blender=fake_blender.install(tmp_path / "blender").program)
    view = ended(store, order_id)
    check_files(store, order_id, view, [("models", ".glb"), ("art", ".png")])
    if "from_picture" in text:
        assert view["files"][0]["provenance"]["reference"]["mode"] == "source"


@pytest.mark.parametrize("state", [orders.RUNNING, orders.DONE], ids=["at the take", "at the finish"])
def test_one_refused_write_of_the_record_loses_no_order(store, start, monkeypatch, state):
    order_id = submit(store)
    replace, refused = os.replace, []

    def refusing(source, target):
        if not refused and Path(target).name == orders.RECORD_FILE and json.loads(Path(source).read_bytes())["state"] == state:
            refused.append(target)
            raise PermissionError("Access is denied")
        replace(source, target)

    monkeypatch.setattr(os, "replace", refusing)
    start()
    check_files(store, order_id, ended(store, order_id), [("art", ".png")] * 2)
    assert refused
    assert orders.OrderStore(store.folder.parent).view(order_id)["state"] == "done"


def test_a_run_without_blender_fails_with_its_sentence(store, start, tmp_path):
    none = "import artgen_blender, ci_generate\nartgen_blender.find_blender = lambda explicit=None: None\nsys.exit(ci_generate.main())"
    order_id = submit(store, order_text(preset="model"))
    start(script=script(tmp_path, none))
    view = ended(store, order_id)
    assert view["state"] == "failed" and view["files"] == []
    assert view["note"].startswith("a run of 3D models needs Blender")


def test_a_run_reports_how_far_it_is(store, start, tmp_path):
    go = tmp_path / "go"
    body = f"""import time
from pathlib import Path
print("for the app chess", flush=True)
print("[1/4] a.png", flush=True)
while not Path({str(go)!r}).exists():
    time.sleep(0.02)
print("pictures: 1 of 2", flush=True)
print("error: the disk is\\tfull", flush=True)
sys.exit(1)"""
    order_id = submit(store)
    start(script=script(tmp_path, body))
    assert until(lambda: store.view(order_id).get("percent")) == 25
    go.touch()
    assert ended(store, order_id)["note"] == "the disk is full"


def test_a_preset_that_starts_with_a_dash_reaches_the_run(store, start, tmp_path):
    body = """import argparse
parser = argparse.ArgumentParser()
parser.add_argument("--preset")
print("error: preset " + parser.parse_known_args()[0].preset)
sys.exit(1)"""
    order_id = submit(store)
    store._records[order_id]["preset"] = "-x"
    start(script=script(tmp_path, body))
    assert ended(store, order_id)["note"] == "preset -x"


def test_a_crash_without_a_reason_names_the_exit_code(store, start, tmp_path):
    order_id = submit(store)
    start(script=script(tmp_path, "sys.exit(3)"))
    assert ended(store, order_id)["note"] == "the generation ended with exit code 3"


def test_orders_wait_for_the_gpu_and_cancel_queued_or_running(store, start, held_gpu):
    first, second = (submit(store, key=key) for key in ("a", "b"))
    runner = start()
    until(lambda: store.view(first).get("note") == ci_generate.WAITING_LINE)
    assert store.view(second)["state"] == "queued" and store.view(second)["ahead"] == 1
    store.cancel(second)
    assert store.view(second)["state"] == "canceled"
    pid = runner.process.pid
    store.cancel(first)
    assert ended(store, first)["state"] == "canceled"
    until(lambda: runner.process is None)
    assert not alive(pid)
    assert "cancelled" in log_of(store, first)


# A run that ignores its cancel file and has a child of its own, as a model run has Blender
DEAF = """import subprocess, time
from pathlib import Path
child = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(600)"])
Path({marker!r}).write_text(str(child.pid))
time.sleep(600)"""


def gone(pid):
    """Waits: a killed child of a killed parent stays a zombie until its new parent reaps it."""
    return until(lambda: not alive(pid))


def test_a_run_that_ignores_the_cancel_is_killed_with_its_children(store, start, tmp_path):
    marker = tmp_path / "child"
    order_id = submit(store)
    runner = start(script=script(tmp_path, DEAF.format(marker=str(marker))), cancel_grace_s=0.3)
    until(lambda: marker.is_file() and marker.read_text())
    pid = runner.process.pid
    store.cancel(order_id)
    assert ended(store, order_id)["state"] == "canceled"
    assert gone(pid) and gone(int(marker.read_text()))


def test_a_stop_kills_the_run_and_the_next_start_runs_it_once_more(store, start, tmp_path):
    marker = tmp_path / "child"
    deaf = script(tmp_path, DEAF.format(marker=str(marker)))
    order_id = submit(store)
    runner = start(script=deaf, stop_grace_s=0.3)
    until(lambda: marker.is_file() and marker.read_text())
    pid = runner.process.pid
    runner.stop()
    assert gone(pid) and gone(int(marker.read_text()))
    assert store.view(order_id)["state"] == "running" and runner.process is None

    start()
    check_files(store, order_id, ended(store, order_id), [("art", ".png")] * 2)
    assert (store.folder_of(order_id) / "run-1" / server_run.CANCEL_FILE).is_file()
    assert (store.folder_of(order_id) / "run-2" / "out").is_dir()


def test_an_order_interrupted_twice_fails(tmp_path):
    store = orders.OrderStore(tmp_path / "data")
    order_id = submit(store)
    canceled = submit(store, key="k2")
    store.take_next()
    store.take_next()
    store.cancel(canceled)

    runner = server_run.Runner(store)
    runner._recover()
    assert store.view(order_id)["state"] == "queued" and store.view(canceled)["state"] == "canceled"
    store.take_next()
    runner._recover()
    view = store.view(order_id)
    assert view["state"] == "failed" and "restarted twice" in view["note"]
