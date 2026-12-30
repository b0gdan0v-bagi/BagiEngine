"""
The queue of the generation service: one order at a time, each run as `ci_generate.py --any-app` in a child process, which is the job
`generate` of the engine's pipeline (tools/artgen/ci/CLAUDE.md, "The engine's pipeline"). Every attempt has a folder of its own,
`<order>/run-<k>/`, so a child that outlived a killed service writes where nothing reads. Standard library only.
"""

import os
import re
import shutil
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import artgen_server_orders as orders  # noqa: E402
import artgen_store  # noqa: E402
import ci_generate  # noqa: E402

SCRIPT = Path(__file__).resolve().parent / "ci_generate.py"
CANCEL_FILE = "cancel"
LOG_FILE = "log"
POLL_SECONDS = 0.2
IDLE_SECONDS = 60.0
RETRY_SECONDS = 5.0
# A cancel does not cut short a start of ComfyUI (`artgen_setup.start` may wait 180 s) nor one model in Blender
CANCEL_GRACE_SECONDS = 240.0
# Whoever stops the service waits for it, and so does a shutdown of the system. What the kill leaves running (ComfyUI, outside
# Windows) is stopped by the next run
STOP_GRACE_SECONDS = 20.0
# The client cuts a longer note
MAX_NOTE = 300
PROGRESS = re.compile(r"\[(\d+)/(\d+)\] ")
# The lines of `ci_generate.py` that say what a model run is busy with after its generation
STAGE_LINES = ("pictures: ", "scene: ")
STARTED_LINE = "for the app "
ERROR_PREFIX = "error: "


def _python():
    """The interpreter of a child: a service without a console (pythonw) still needs one whose output can be read."""
    executable = Path(sys.executable)
    if os.name == "nt" and executable.name.lower() == "pythonw.exe":
        executable = executable.with_name("python.exe")
    return str(executable)


def _own_group():
    """A child that is killed with all it started, and that a Ctrl+C in the service's console does not reach."""
    if os.name == "nt":
        return {"creationflags": subprocess.CREATE_NO_WINDOW}
    return {"start_new_session": True}


def _kill_tree(process):
    if os.name == "nt":
        subprocess.run(["taskkill", "/T", "/F", "/PID", str(process.pid)], capture_output=True, check=False,
                       creationflags=subprocess.CREATE_NO_WINDOW)
    else:
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
    process.kill()
    process.wait()


def _one_line(text):
    return " ".join("".join(char if char.isprintable() else " " for char in text).split())[:MAX_NOTE]


class _Lines:
    """The lines a growing log file has got since the last call."""

    def __init__(self, path):
        self._file = open(path, "rb")
        self._rest = b""

    def read(self, last=False):
        *lines, self._rest = (self._rest + self._file.read()).split(b"\n")
        if last and self._rest:
            lines.append(self._rest)
            self._rest = b""
        return [line.decode("utf-8", "replace").rstrip("\r") for line in lines]

    def close(self):
        self._file.close()


class Runner:
    """Runs the queued orders of `store` on a thread of its own, from `start` to `stop`. `generator`, `url` and `blender` go to every
    run; `script` and the times are the tests' seams."""

    def __init__(self, store, generator="comfyui", url=None, blender=None, script=SCRIPT, cancel_grace_s=CANCEL_GRACE_SECONDS,
                 stop_grace_s=STOP_GRACE_SECONDS, poll_s=POLL_SECONDS):
        self._store = store
        self._generator = generator
        self._url = url
        self._blender = os.path.abspath(blender) if blender else None
        self._script = Path(script)
        self._cancel_grace_s = cancel_grace_s
        self._stop_grace_s = stop_grace_s
        self._poll_s = poll_s
        self._stopping = threading.Event()
        self._thread = None
        self.process = None  # the child of the order in work

    def start(self):
        self._recover()
        self._thread = threading.Thread(target=self._work, name="artgen-runs", daemon=True)
        self._thread.start()

    def stop(self):
        """Ends the run in work as a cancel does, with a shorter grace, and leaves its order to the next start."""
        self._stopping.set()
        with self._store.changed:
            self._store.changed.notify_all()
        if self._thread:
            self._thread.join()
            self._thread = None

    def _recover(self):
        """An order whose run the service did not see end is queued again once: a reboot must not lose it, and one that takes the
        machine down must not come back for ever."""
        for record in self._store.running():
            old = self._store.folder_of(record["id"]) / f"run-{record['runs']}"
            if old.is_dir():
                (old / CANCEL_FILE).touch()  # a child that outlived the service stops making what nothing reads
            if record["cancel"]:
                self._store.finish(record["id"], orders.CANCELED)
            elif not record["restarts"]:
                self._store.requeue(record["id"])
            else:
                self._store.finish(record["id"], orders.FAILED, "the service restarted twice while the order ran")

    def _work(self):
        while not self._stopping.is_set():
            try:
                self._next()
            except Exception as error:  # one order, or a disk that refuses a write, must not end the queue
                print(f"warning: the queue: {error!r}", file=sys.stderr, flush=True)
                self._stopping.wait(RETRY_SECONDS)

    def _next(self):
        """Runs the oldest queued order, or waits for one."""
        with self._store.changed:
            if self._stopping.is_set():
                return
            record = self._store.take_next()
            if record is None:
                self._store.changed.wait(IDLE_SECONDS)
        if record is None:
            self._store.purge()
            return
        try:
            self._run(record)
        except Exception as error:
            self._store.finish(record["id"], orders.FAILED, _one_line(f"the service could not run the order: {error}"))
            raise

    def _command(self, record, folder):
        command = [_python(), str(self._script), "--app-root", str(folder / "app"), "--any-app",
                   f"--preset={record['preset']}",  # one word: a name may start with a dash
                   "--count", str(record["count"]), "--subject-file", str(folder / orders.ORDER_FILE),
                   "--max-order-bytes", str(orders.MAX_ORDER_BYTES), "--out", str(folder / orders.OUT_DIR),
                   "--generator", self._generator, "--cancel-file", str(folder / CANCEL_FILE)]
        if self._url:
            command += ["--url", self._url]
        if self._blender:
            command += ["--blender", self._blender]
        return command

    def _run(self, record):
        order_id = record["id"]
        order_folder = self._store.folder_of(order_id)
        folder = order_folder / f"run-{record['runs']}"
        (folder / "app").mkdir(parents=True)
        shutil.copyfile(order_folder / orders.ORDER_FILE, folder / orders.ORDER_FILE)
        # The order's app and a model store of its own, never the CI's
        env = {**os.environ, ci_generate.APP_ENV: record["app"], artgen_store.HOME_ENV: str(folder / "store"), "PYTHONUTF8": "1"}
        env.pop(artgen_store.RUN_ENV, None)
        log = folder / LOG_FILE
        with open(log, "wb") as output:
            process = subprocess.Popen(self._command(record, folder), stdin=subprocess.DEVNULL, stdout=output,
                                       stderr=subprocess.STDOUT, env=env, **_own_group())
        try:
            self.process = process
            code, reason = self._follow(order_id, process, folder / CANCEL_FILE, log)
        finally:
            if process.poll() is None:
                _kill_tree(process)
            self.process = None
        files = orders.files_of(folder, order_folder) if code == ci_generate.EXIT_OK else []
        if files:
            self._store.finish(order_id, orders.DONE, files=files)
        elif self._store.cancel_requested(order_id):
            self._store.finish(order_id, orders.CANCELED)
        elif self._stopping.is_set():
            return  # left running: the next start queues it again
        elif code == ci_generate.EXIT_CANCELLED:
            self._store.finish(order_id, orders.CANCELED)
        else:
            if code == ci_generate.EXIT_OK:
                reason = "the run made no file"
            self._store.finish(order_id, orders.FAILED, _one_line(reason or f"the generation ended with exit code {code}"))

    def _follow(self, order_id, process, cancel_file, log):
        """Waits for the child, reports its lines and tells it of a cancel or a stop; (its exit code, its last error or "")."""
        lines = _Lines(log)
        reason, told = "", None
        try:
            while True:
                code = process.poll()
                for line in lines.read(last=code is not None):
                    reason = self._report(order_id, line) or reason
                if code is not None:
                    return code, reason
                stopping = self._stopping.is_set()
                if stopping or self._store.cancel_requested(order_id):
                    if told is None:
                        cancel_file.touch()
                        told = time.monotonic()
                    if time.monotonic() - told >= (self._stop_grace_s if stopping else self._cancel_grace_s):
                        _kill_tree(process)
                        continue
                time.sleep(self._poll_s)
        finally:
            lines.close()

    def _report(self, order_id, line):
        """What a line of a run says of its progress; the reason when it is an error."""
        if match := PROGRESS.match(line):
            made, total = int(match[1]), int(match[2])
            if total:
                self._store.progress(order_id, percent=min(100, made * 100 // total), note="")
        elif line == ci_generate.WAITING_LINE or line.startswith(STAGE_LINES):
            self._store.progress(order_id, note=_one_line(line))
        elif line.startswith(STARTED_LINE):
            self._store.progress(order_id, note="")  # the wait for the GPU is over
        elif line.startswith(ERROR_PREFIX):
            return line[len(ERROR_PREFIX):]
        return ""
