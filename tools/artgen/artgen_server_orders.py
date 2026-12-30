"""
The orders of the generation service, the server of the order API (src/Widgets/ArtGen/Gpu/CLAUDE.md, "The server's API"): a
submission checked as the run of it will check it, one folder per order under the data folder with its record, and the files of a
finished run that are served. An order is data from outside: nothing is written for a refused one, and no path of a request ever
reaches the file system. Every method of the store may be called from any thread. Standard library only.
"""

import copy
import json
import os
import re
import secrets
import shutil
import sys
import tempfile
import threading
from dataclasses import dataclass
from datetime import datetime, timedelta, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import artgen_ci  # noqa: E402
import artgen_ci_models  # noqa: E402
import artgen_order  # noqa: E402
import artgen_preset  # noqa: E402
import artgen_store  # noqa: E402
import ci_generate  # noqa: E402

QUEUED = "queued"
RUNNING = "running"
DONE = "done"
FAILED = "failed"
CANCELED = "canceled"
OPEN_STATES = (QUEUED, RUNNING)
STATES = (*OPEN_STATES, DONE, FAILED, CANCELED)
# What a person says of a file of a done order; NO_CHOICE takes the word back
CHOICES = ("chosen", "rejected")
NO_CHOICE = "none"
FILE_NUMBER = re.compile(r"0|[1-9][0-9]{0,5}")
# An order with the source picture of a model; the CI's own limit for an entry is smaller
MAX_ORDER_BYTES = 1024 * 1024
# A queue longer than this is nobody's waiting: it keeps a looping client from filling the disk
MAX_OPEN_ORDERS = 16
# The most rows a list answers: the client takes no more
MAX_LISTED = 256
DEFAULT_KEEP_DAYS = 30
KEY = re.compile(r"[A-Za-z0-9_-]{1,64}")
# Short, since a model run nests the machine's store under the order's folder and Windows limits a path
ID_BYTES = 8
ORDERS_DIR = "orders"
RECORD_FILE = "record.json"
ORDER_FILE = "order.txt"
OUT_DIR = "out"
SERVED_SUFFIXES = (".png", ".flac", ".glb")
# The names the client takes (IsArtGenGpuFileName), beside the Windows devices
SERVED_NAME = re.compile(r"[A-Za-z0-9_()+-](?:[A-Za-z0-9 _.()+-]{0,126}[A-Za-z0-9_()+-])?")
# What the service reads of a record besides its id and state, with the types it takes
RECORD_TYPES = {
    "seq": (int,), "owner": (str,), "key": (str,), "app": (str,), "preset": (str,), "subject": (str,), "count": (int,),
    "created": (str,), "finished": (str, type(None)), "cancel": (bool,), "restarts": (int,), "runs": (int,),
    "percent": (int, type(None)), "note": (str,), "files": (list,),
}


class Refused(Exception):
    """A request the store does not take: the HTTP status of the refusal and a sentence for the person."""

    def __init__(self, status, detail):
        super().__init__(detail)
        self.status = status
        self.detail = detail


@dataclass(frozen=True)
class Submission:
    app: str
    count: int
    preset: str  # the order's own, which the run takes whatever the request names
    subject: str
    order: bytes


def _load(folder, raw, app, count):
    """The order of the bytes `raw`, checked by the steps of `ci_generate.step`, in the empty folder `folder`."""
    path = folder / ORDER_FILE
    path.write_bytes(raw)
    order = artgen_order.parse_order(ci_generate.read_subject_file(path, MAX_ORDER_BYTES))
    if order.app and order.app != app:
        raise Refused(422, f"the order is written for the app '{order.app}' and the request names '{app}'")
    if len(order.items) * count > artgen_ci.MAX_PICTURES:
        raise Refused(422, f"{len(order.items)} objects of {count} pictures are more than the {artgen_ci.MAX_PICTURES} a run may hold")
    root = folder / "app"
    artgen_order.materialise(order, root)
    presets = {"": ci_generate.preset_of(root, order.preset)}
    presets.update({item.preset: ci_generate.preset_of(root, item.preset) for item in order.items if item.preset})
    ci_generate.models_run(list(order.items), presets)
    return order


def check_submission(body):
    """The Submission of the body of `POST /orders`, parsed JSON; a Refused with why it is none. Writes only into a temporary folder."""
    if not isinstance(body, dict):
        raise Refused(422, "the request must be one JSON object")
    app, count, preset, text = (body.get(name) for name in ("app", "count", "preset", "order"))
    if not isinstance(app, str) or not artgen_store.is_app_name(app):
        raise Refused(422, "\"app\" must name the project: 1 to 40 of A-Z a-z 0-9 _ -, the first a letter or a digit, no Windows "
                           f"device and not '{artgen_store.INBOX}'")
    if type(count) is not int or not artgen_ci.MIN_COUNT <= count <= artgen_ci.MAX_CI_COUNT:
        raise Refused(422, f"\"count\" must be a whole number from {artgen_ci.MIN_COUNT} to {artgen_ci.MAX_CI_COUNT}")
    if not isinstance(preset, str) or not artgen_preset.PRESET_NAME.fullmatch(preset):
        raise Refused(422, "\"preset\" must be a preset name of 1 to 64 of A-Z a-z 0-9 _ -")
    if not isinstance(text, str) or not artgen_order.is_order(text):
        raise Refused(422, f"\"order\" must be the text of an order: a line 'artgen-order: {artgen_order.VERSION}' and one JSON object")
    try:
        raw = text.encode("utf-8")
    except UnicodeError as error:
        raise Refused(422, "\"order\" is no text that can be written as UTF-8") from error
    if len(raw) > MAX_ORDER_BYTES:
        raise Refused(422, f"\"order\" is over {MAX_ORDER_BYTES} bytes")
    try:
        with tempfile.TemporaryDirectory(prefix="artgen-server-") as folder:
            order = _load(Path(folder), raw, app, count)
    except Refused:
        raise
    except Exception as error:  # a stranger's preset or graph: whatever a reader trips over is a refusal of this order
        raise Refused(422, f"the order is refused: {error}") from error
    subject = ", ".join(item.name or item.text for item in order.items)
    return Submission(app, count, order.preset, subject[:artgen_ci.MAX_FILE_SUBJECT], raw)


def files_of(run_folder, order_folder):
    """The rows of the files of a finished run as the store keeps them: of `out*` under `run_folder` only a picture, a sound or a
    model that has its record. `path` is relative to `order_folder`. The models come first: a client takes only so many rows, and
    of a run of models it takes the models."""
    out = Path(run_folder) / OUT_DIR
    found, names = [], set()
    for folder, artifact in ((artgen_ci_models.models_folder(out), "models"), (out, "art")):
        # `models_folder` answers an absolute path, and so must the other for `relative_to`
        folder = Path(os.path.abspath(folder))
        for path in sorted(folder.rglob("*")) if folder.is_dir() else []:
            record = artgen_ci_models.provenance_of(path)
            if path.suffix not in SERVED_SUFFIXES or path.is_symlink() or not path.is_file() or not record.is_file():
                continue
            if not SERVED_NAME.fullmatch(path.name) or ".." in path.name or artgen_store.is_device_name(path.name) \
                    or path.name.casefold() in names:
                print(f"warning: {path} is not served: a client cannot take a file of this name", file=sys.stderr)
                continue
            try:
                provenance = json.loads(record.read_text(encoding="utf-8"))
                if not isinstance(provenance, dict):
                    raise ValueError("it is no JSON object")
                size, sha256 = path.stat().st_size, artgen_store.file_sha256(path)
            except (OSError, ValueError) as error:
                print(f"warning: {path} is not served: {error}", file=sys.stderr)
                continue
            names.add(path.name.casefold())
            found.append({"n": len(found), "artifact": artifact, "name": path.name, "size": size, "sha256": sha256,
                          "provenance": provenance, "path": path.relative_to(os.path.abspath(order_folder)).as_posix()})
    return found


def _stamp(moment):
    return moment.isoformat(timespec="seconds")


def _check_record(record):
    """Raises for a record that would stop the service at a later read of it."""
    for name, types in RECORD_TYPES.items():
        if type(record[name]) not in types:  # not isinstance: a bool is no number here
            raise ValueError(f"\"{name}\" is of the wrong type")
    if not all(type(row["n"]) is int and type(row["path"]) is str for row in record["files"]):
        raise ValueError("a row of \"files\" has no number or no path")
    # `purge` compares it with the clock, which has a zone
    if record["state"] not in OPEN_STATES and datetime.fromisoformat(record["finished"]).tzinfo is None:
        raise ValueError("\"finished\" has no time zone")


class OrderStore:
    """The orders kept under `<data>/orders/<id>/`. A record is written whole and renamed over the old one, so a kill leaves one of
    the two. A change the disk refuses raises and is not made, except the end of an order (`finish`). `changed` is notified at every
    new order and every cancel; `now` is the clock (the tests' seam)."""

    def __init__(self, data, keep_days=DEFAULT_KEEP_DAYS, now=None):
        self.folder = Path(os.path.abspath(data)) / ORDERS_DIR
        self.changed = threading.Condition(threading.RLock())
        self._keep = timedelta(days=keep_days)
        self._now = now or (lambda: datetime.now(timezone.utc))
        self._records = {}
        self.folder.mkdir(parents=True, exist_ok=True)
        self._load()
        self.purge()

    def folder_of(self, order_id):
        return self.folder / order_id

    def _load(self):
        for folder in sorted(self.folder.iterdir()):
            if not folder.is_dir():
                continue
            path = folder / RECORD_FILE
            if not path.exists():  # a submission that was killed before it was answered
                shutil.rmtree(folder, ignore_errors=True)
                continue
            try:
                record = json.loads(path.read_text(encoding="utf-8"))
                if record["id"] != folder.name or record["state"] not in STATES:
                    raise ValueError("it is the record of no order of this folder")
                _check_record(record)
                self._records[record["id"]] = record
            except (OSError, ValueError, KeyError, TypeError) as error:
                print(f"warning: the order of {folder} is left out: {error}", file=sys.stderr)

    def _save(self, record):
        path = self.folder_of(record["id"]) / RECORD_FILE
        part = path.with_name(path.name + ".tmp")
        part.write_text(json.dumps(record), encoding="utf-8")
        artgen_store.replace_file(part, path)

    def _commit(self, record, **changes):
        """Writes `record` with `changes` and only then keeps it."""
        changed = {**record, **changes}
        self._save(changed)
        self._records[changed["id"]] = changed
        return changed

    def _known(self, owner, key):
        return next((record["id"] for record in self._records.values() if record["owner"] == owner and record["key"] == key), None)

    def submit(self, owner, body):
        """The id of the order of `body` for the token name `owner`: the one that name already has under the same `key`, however the
        rest of the body looks now, else a new queued one. A Refused writes nothing."""
        key = body.get("key") if isinstance(body, dict) else None
        if not isinstance(key, str) or not KEY.fullmatch(key):
            raise Refused(422, "\"key\" must be 1 to 64 of A-Z a-z 0-9 _ -")
        with self.changed:
            if known := self._known(owner, key):
                return known
        submission = check_submission(body)  # outside the lock: it reads and writes files
        self.purge()
        with self.changed:
            if known := self._known(owner, key):
                return known
            if sum(record["state"] in OPEN_STATES for record in self._records.values()) >= MAX_OPEN_ORDERS:
                raise Refused(429, f"{MAX_OPEN_ORDERS} orders are waiting already: cancel one or wait")
            order_id = secrets.token_hex(ID_BYTES)
            record = {
                "id": order_id, "seq": 1 + max((each["seq"] for each in self._records.values()), default=0), "owner": owner,
                "key": key, "app": submission.app, "preset": submission.preset, "subject": submission.subject,
                "count": submission.count, "created": _stamp(self._now()), "state": QUEUED, "finished": None, "cancel": False,
                "restarts": 0, "runs": 0, "percent": None, "note": "", "files": [],
            }
            folder = self.folder_of(order_id)
            folder.mkdir()
            try:
                (folder / ORDER_FILE).write_bytes(submission.order)
                self._save(record)
            except OSError:
                shutil.rmtree(folder, ignore_errors=True)
                raise
            self._records[order_id] = record
            self.changed.notify_all()
            return order_id

    def _find(self, order_id):
        record = self._records.get(order_id)
        if record is None:
            raise Refused(404, "there is no such order")
        return record

    def record(self, order_id):
        """A copy of the record of an order, `owner` among it; a Refused (404) without one."""
        with self.changed:
            return copy.deepcopy(self._find(order_id))

    def _newest(self):
        return sorted(self._records.values(), key=lambda record: record["seq"], reverse=True)

    def rows(self, owner=None):
        """The rows of `GET /orders`, the newest first: of the token name `owner`, of everyone without one."""
        with self.changed:
            names = ("id", "key", "app", "state", "preset", "subject", "created")
            return [{name: record[name] for name in names} for record in self._newest() if owner in (None, record["owner"])][:MAX_LISTED]

    def view(self, order_id):
        """The answer of `GET /orders/{id}`; a Refused (404) without the order."""
        with self.changed:
            record = self._find(order_id)
            answer = {name: record[name] for name in ("id", "state", "preset", "subject", "created")}
            answer["files"] = [{name: value for name, value in row.items() if name != "path"} for row in record["files"]]
            if record["state"] == QUEUED:
                answer["ahead"] = sum(each["state"] in OPEN_STATES and each["seq"] < record["seq"] for each in self._records.values())
            if record["state"] == RUNNING and record["percent"] is not None:
                answer["percent"] = record["percent"]
            if record["note"]:
                answer["note"] = record["note"]
            return copy.deepcopy(answer)

    def file_path(self, order_id, n):
        """The file `n` of an order, by the path the store kept: a Refused 404 for an unknown order or number, 410 for a file that
        is gone."""
        with self.changed:
            row = next((row for row in self._find(order_id)["files"] if row["n"] == n), None)
        if row is None:
            raise Refused(404, "the order has no file of this number")
        path = self.folder_of(order_id) / row["path"]
        if not path.is_file():
            raise Refused(410, "the file is gone")
        return path

    def _ending(self, state, note="", files=()):
        """What the record of an order gets when it ends."""
        return {"state": state, "note": note, "files": list(files), "percent": None, "finished": _stamp(self._now())}

    def cancel(self, order_id):
        """A queued order ends at once, a running one is marked for the runner; an ended one stays as it is."""
        with self.changed:
            record = self._find(order_id)
            if record["state"] == QUEUED:
                self._commit(record, **self._ending(CANCELED))
            elif record["state"] == RUNNING and not record["cancel"]:
                self._commit(record, cancel=True)
            self.changed.notify_all()

    def choose(self, order_id, body):
        """The choice of `POST /orders/{id}/choice`: only the files `body` names change, all of them or, with a Refused (404 for an
        unknown order or number, 409 for an order that is not done, 422 for a bad body), none."""
        with self.changed:
            record = self._find(order_id)
            if record["state"] != DONE:
                raise Refused(409, "only the files of a done order are chosen")
            words = body.get("files") if isinstance(body, dict) else None
            if not isinstance(words, dict) or not all(FILE_NUMBER.fullmatch(n) and word in (*CHOICES, NO_CHOICE)
                                                      for n, word in words.items()):
                raise Refused(422, f"\"files\" must give each file number one of: {', '.join((*CHOICES, NO_CHOICE))}")
            files = copy.deepcopy(record["files"])
            rows = {str(row["n"]): row for row in files}
            if words.keys() - rows.keys():
                raise Refused(404, "the order has no file of this number")
            for n, word in words.items():
                if word == NO_CHOICE:
                    rows[n].pop("choice", None)
                else:
                    rows[n]["choice"] = word
            self._commit(record, files=files)

    def cancel_requested(self, order_id):
        with self.changed:
            return self._find(order_id)["cancel"]

    def take_next(self):
        """Marks the oldest queued order as running and answers a copy of its record, None without one."""
        with self.changed:
            queued = [record for record in self._records.values() if record["state"] == QUEUED]
            if not queued:
                return None
            record = min(queued, key=lambda each: each["seq"])
            return copy.deepcopy(self._commit(record, state=RUNNING, runs=record["runs"] + 1, percent=None, note=""))

    def progress(self, order_id, percent=None, note=None):
        """What the run in work says of itself; not written to disk, a restart runs the order anew."""
        with self.changed:
            record = self._find(order_id)
            if percent is not None:
                record["percent"] = percent
            if note is not None:
                record["note"] = note

    def finish(self, order_id, state, note="", files=()):
        """Ends an order as `state`, with the rows of `files_of` for a done one. It is kept also when the disk refuses the record:
        the run is over, and nothing would end the order again. A restart before a later write takes it for interrupted."""
        with self.changed:
            record = {**self._find(order_id), **self._ending(state, note, files)}
            self._records[order_id] = record
            try:
                self._save(record)
            except OSError as error:
                print(f"warning: the end of the order {order_id} is not written: {error}", file=sys.stderr, flush=True)

    def running(self):
        """Copies of the records left `running`: at the start of the service, those whose run it did not see end."""
        with self.changed:
            return [copy.deepcopy(record) for record in self._records.values() if record["state"] == RUNNING]

    def requeue(self, order_id):
        with self.changed:
            record = self._find(order_id)
            self._commit(record, state=QUEUED, restarts=record["restarts"] + 1, percent=None, note="")
            self.changed.notify_all()

    def purge(self):
        """Removes the ended orders older than the days they are kept."""
        with self.changed:
            oldest = self._now() - self._keep
            for order_id, record in list(self._records.items()):
                if record["state"] in OPEN_STATES or datetime.fromisoformat(record["finished"]) >= oldest:
                    continue
                shutil.rmtree(self.folder_of(order_id), ignore_errors=True)
                del self._records[order_id]
