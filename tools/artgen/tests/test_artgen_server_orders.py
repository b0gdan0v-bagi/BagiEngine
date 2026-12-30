"""artgen_server_orders.py: what the generation service takes as an order, keeps on disk and serves of a finished run."""

import base64
import hashlib
import json
import os
import sys
from datetime import datetime, timedelta, timezone
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_server_orders as orders  # noqa: E402
from artgen_generators import tiny_png  # noqa: E402


def order_text(app="chess", preset="sprite", title="An order", **data):
    body = {"app": app, "preset": preset, "subject": "a red gem", **data}
    if "subjects" in data:
        del body["subject"]
    return f"{title}\n\nartgen-order: 1\n{json.dumps(body)}\n"


def submission(key="k1", **change):
    return {"app": "chess", "count": 2, "key": key, "preset": "sprite", "order": order_text(), **change}


def source_order():
    """An order of a model made from a picture, as a preset of the order carries one."""
    preset = json.loads((ARTGEN_DIR / "presets" / "model.json").read_text(encoding="utf-8"))
    preset["reference"] = {"mode": "source", "image": "assets/artgen/rook.png"}
    return order_text(preset="from_picture", presets={"from_picture": preset},
                      files={"assets/artgen/rook.png": base64.b64encode(tiny_png(8, 8, (1, 2, 3))).decode("ascii")})


@pytest.fixture
def store(tmp_path):
    return orders.OrderStore(tmp_path / "data")


def kept(store):
    return sorted(path.name for path in store.folder.iterdir())


def test_a_submitted_order_is_queued_with_its_text_and_row(store):
    body = submission()
    order_id = store.submit("mac", body)
    record = store.record(order_id)
    assert (record["state"], record["owner"], record["count"]) == ("queued", "mac", 2)
    assert (store.folder_of(order_id) / orders.ORDER_FILE).read_text(encoding="utf-8") == body["order"]
    [row] = store.rows()
    assert datetime.fromisoformat(row.pop("created")).utcoffset() == timedelta(0)
    assert row == {"id": order_id, "key": "k1", "app": "chess", "state": "queued", "preset": "sprite", "subject": "a red gem"}
    assert store.view(order_id)["ahead"] == 0 and store.view(order_id)["files"] == []


def test_the_rows_name_the_orders_preset_and_objects(store):
    text = order_text(preset="sfx", subjects=[{"name": "hit", "text": "a hit"}, {"name": "coin", "text": "a coin"}])
    order_id = store.submit("mac", submission(order=text))
    assert (store.view(order_id)["preset"], store.view(order_id)["subject"]) == ("sfx", "hit, coin")


def test_a_model_from_a_picture_is_taken(store):
    assert store.submit("mac", submission(order=source_order()))


@pytest.mark.parametrize("change, message", [
    ({"app": "inbox"}, "\"app\" must name the project"),
    ({"app": "other"}, "written for the app 'chess'"),
    ({"count": "2"}, "\"count\""),
    ({"count": 65}, "\"count\""),
    ({"count": True}, "\"count\""),
    ({"preset": "../x"}, "\"preset\""),
    ({"key": ""}, "\"key\""),
    ({"order": "a red gem"}, "the text of an order"),
    ({"order": "artgen-order: 1\nnot json"}, "not one JSON object"),
    ({"order": order_text(preset="nobody")}, "no preset 'nobody'"),
    ({"order": order_text(preset="sprite_gemini")}, "paid provider"),
    ({"order": order_text(preset="mine", presets={"mine": {"preset": 1, "prompt": "x", "provider": "gemini"}})}, "cannot spend money"),
    ({"order": order_text(preset="mine", presets={"mine": {"preset": 1, "prompt": "x", "workflow": "nothing"}})}, "refused"),
    ({"order": order_text(subjects=[{"name": "a", "text": "a"}, {"name": "b", "text": "b", "preset": "model"}])}, "not both"),
    ({"order": order_text(subjects=[{"name": f"g{index}", "text": "a gem"} for index in range(9)]), "count": 64}, "more than the"),
    ({"order": order_text(title="bell \x07")}, "control character"),
    ({"order": order_text(title="x" * orders.MAX_ORDER_BYTES)}, "over"),
    ({"order": order_text(title="\udc80")}, "UTF-8"),
])
def test_a_bad_submission_is_refused_and_writes_nothing(store, change, message):
    with pytest.raises(orders.Refused, match=message) as refused:
        store.submit("mac", submission(**change))
    assert refused.value.status == 422
    assert kept(store) == [] and store.rows() == []


def test_a_body_that_is_no_object_is_refused(store):
    for body in (None, [], "order", 3):
        with pytest.raises(orders.Refused):
            store.submit("mac", body)
    assert kept(store) == []


def test_the_same_key_of_one_name_is_the_same_order(store):
    first = store.submit("mac", submission())
    assert store.submit("mac", submission(order="broken")) == first, "a lost answer is sent again as it is"
    other = store.submit("phone", submission())
    assert other != first and len(kept(store)) == 2
    assert [row["id"] for row in store.rows()] == [other, first]
    assert [row["id"] for row in store.rows("mac")] == [first]


def test_only_so_many_orders_wait(store):
    taken = [store.submit("mac", submission(key=f"k{index}")) for index in range(orders.MAX_OPEN_ORDERS)]
    with pytest.raises(orders.Refused) as refused:
        store.submit("mac", submission(key="more"))
    assert refused.value.status == 429 and len(kept(store)) == orders.MAX_OPEN_ORDERS
    assert store.submit("mac", submission(key="k0")) == taken[0]
    store.cancel(taken[0])
    assert store.submit("mac", submission(key="more"))


def test_the_queue_is_oldest_first_and_counts_what_is_ahead(store):
    first, second, third = (store.submit("mac", submission(key=key)) for key in ("a", "b", "c"))
    assert store.view(third)["ahead"] == 2
    assert store.take_next()["id"] == first
    assert store.view(third)["ahead"] == 2 and "ahead" not in store.view(first)
    store.cancel(second)
    assert store.view(second)["state"] == "canceled" and store.view(third)["ahead"] == 1
    store.cancel(first)
    assert store.view(first)["state"] == "running" and store.cancel_requested(first)
    with pytest.raises(orders.Refused) as unknown:
        store.cancel("nothing")
    assert unknown.value.status == 404


def test_orders_are_read_back_after_a_restart(tmp_path):
    store = orders.OrderStore(tmp_path / "data")
    done, running, queued = (store.submit("mac", submission(key=key)) for key in ("a", "b", "c"))
    store.take_next()
    store.finish(done, orders.DONE, files=[{"n": 0, "artifact": "art", "name": "a.png", "path": "a.png"}])
    store.take_next()
    half = store.folder / "half"
    half.mkdir()
    (half / orders.ORDER_FILE).write_text("x", encoding="utf-8")

    again = orders.OrderStore(tmp_path / "data")
    assert again.rows() == store.rows()
    assert again.view(done) == store.view(done)
    assert again.view(done)["files"] == [{"n": 0, "artifact": "art", "name": "a.png"}]
    assert [record["id"] for record in again.running()] == [running]
    assert again.take_next()["id"] == queued
    assert not half.exists()
    assert again.submit("mac", submission(key="d")) == again.rows()[0]["id"], "a new order stays the newest"


def test_a_change_the_disk_refuses_is_not_made_but_the_end_of_a_run_is_kept(store, monkeypatch):
    order_id = store.submit("mac", submission())

    def refusing(source, target):
        raise OSError("the disk is full")

    with monkeypatch.context() as patch:
        patch.setattr(os, "replace", refusing)
        for change in (store.take_next, lambda: store.cancel(order_id)):
            with pytest.raises(OSError):
                change()
            assert store.view(order_id)["state"] == "queued"
    store.take_next()
    with monkeypatch.context() as patch:
        patch.setattr(os, "replace", refusing)
        store.finish(order_id, orders.DONE, files=[{"n": 0, "path": "a.png"}])
        with pytest.raises(OSError):
            store.choose(order_id, {"files": {"0": "chosen"}})
    assert store.view(order_id)["state"] == "done" and store.view(order_id)["files"] == [{"n": 0}]


@pytest.mark.parametrize("damage", [
    lambda record: record.pop("runs"), lambda record: record.pop("owner"), lambda record: record.update(seq="1"),
    lambda record: record.update(files=[{"n": 0}]), lambda record: record.update(state=orders.DONE, finished=None),
    lambda record: record.update(state=orders.DONE, finished="2026-01-01T00:00:00"),
], ids=["no runs", "no owner", "a text seq", "a file without path", "ended without a time", "a time without a zone"])
def test_a_damaged_record_is_left_out_and_stops_nothing(tmp_path, capsys, damage):
    store = orders.OrderStore(tmp_path / "data")
    damaged, sound = (store.submit("mac", submission(key=key)) for key in ("a", "b"))
    path = store.folder_of(damaged) / orders.RECORD_FILE
    record = json.loads(path.read_text(encoding="utf-8"))
    damage(record)
    path.write_text(json.dumps(record), encoding="utf-8")

    again = orders.OrderStore(tmp_path / "data")
    assert "is left out" in capsys.readouterr().err
    again.purge()
    assert [row["id"] for row in again.rows("mac")] == [sound]
    assert again.take_next()["id"] == sound and again.take_next() is None


def lay_out(run_folder, relative, content=b"bytes", record=True):
    path = run_folder / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(content)
    if record is True:
        record = {"seed": 7}
    if record is not False:
        path.with_name(path.stem + ".artgen.json").write_text(json.dumps(record), encoding="utf-8")


def test_the_files_of_a_run_are_those_a_client_may_take(tmp_path):
    order_folder = tmp_path / "order"
    run = order_folder / "run-1"
    lay_out(run, "out/rook_1.png", b"picture")
    lay_out(run, "out/hit_2.flac", b"sound")
    lay_out(run, "out-models/rook_1.glb", b"model")
    lay_out(run, "out-models/rook_1.raw.glb", record=False)
    lay_out(run, "out-models/none.txt", record=False)
    lay_out(run, "out/no_record.png", record=False)
    lay_out(run, "out/notes.json")
    lay_out(run, "out/nul.png")
    lay_out(run, "out/broken.png", record="no object")
    lay_out(run, "out-scene/models.blend")
    lay_out(run, "store/kept.glb")
    found = orders.files_of(run, order_folder)
    assert [(row["n"], row["artifact"], row["name"], row["path"]) for row in found] == [
        (0, "models", "rook_1.glb", "run-1/out-models/rook_1.glb"),
        (1, "art", "hit_2.flac", "run-1/out/hit_2.flac"),
        (2, "art", "rook_1.png", "run-1/out/rook_1.png"),
    ]
    model = found[0]
    assert (model["size"], model["sha256"], model["provenance"]) == (5, hashlib.sha256(b"model").hexdigest(), {"seed": 7})


def test_a_file_is_served_by_its_number_only(store):
    order_id = store.submit("mac", submission())
    store.take_next()
    folder = store.folder_of(order_id)
    lay_out(folder / "run-1", "out/rook_1.png", b"picture")
    store.finish(order_id, orders.DONE, files=orders.files_of(folder / "run-1", folder))
    [row] = store.view(order_id)["files"]
    assert "path" not in row and row["n"] == 0
    assert store.file_path(order_id, 0).read_bytes() == b"picture"
    with pytest.raises(orders.Refused) as unknown:
        store.file_path(order_id, 1)
    assert unknown.value.status == 404
    store.file_path(order_id, 0).unlink()
    with pytest.raises(orders.Refused) as gone:
        store.file_path(order_id, 0)
    assert gone.value.status == 410


def test_ended_orders_are_removed_after_the_days_they_are_kept(tmp_path):
    moment = datetime(2026, 1, 1, tzinfo=timezone.utc)
    store = orders.OrderStore(tmp_path / "data", keep_days=30, now=lambda: moment)
    ended, waiting = (store.submit("mac", submission(key=key)) for key in ("a", "b"))
    store.cancel(ended)
    moment += timedelta(days=30)
    store.purge()
    assert store.folder_of(ended).is_dir()
    moment += timedelta(seconds=1)
    store.purge()
    assert [row["id"] for row in store.rows()] == [waiting] and kept(store) == [waiting]
    assert store.submit("mac", submission(key="a")) != ended


def test_the_list_answers_the_newest_rows(store, monkeypatch):
    monkeypatch.setattr(orders, "MAX_LISTED", 2)
    taken = [store.submit("mac", submission(key=f"k{index}")) for index in range(3)]
    assert [row["id"] for row in store.rows()] == [taken[2], taken[1]]
