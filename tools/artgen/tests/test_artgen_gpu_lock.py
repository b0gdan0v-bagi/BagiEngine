"""artgen_gpu_lock.py: the lock that keeps the art jobs of a machine one at a time."""

import subprocess
import sys
import threading
import time
from pathlib import Path

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_gpu_lock  # noqa: E402

LIMIT_S = 60
# Takes the lock, leaves a child behind that lives until the test closes stdin, and stays
HOLDER = f"""
import subprocess, sys, time
sys.path.insert(0, {str(ARTGEN_DIR)!r})
import artgen_gpu_lock
lock = artgen_gpu_lock.FileLock(sys.argv[1])
assert lock.try_acquire()
subprocess.Popen([sys.executable, "-c", "import sys; sys.stdin.read()"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
print("held", flush=True)
time.sleep({LIMIT_S})
"""


class Flag:
    def __init__(self):
        self.value = False

    def is_set(self):
        return self.value


def test_two_holders_exclude_each_other(tmp_path):
    path = tmp_path / "made" / "gpu.lock"
    first, second = artgen_gpu_lock.FileLock(path), artgen_gpu_lock.FileLock(path)
    assert not artgen_gpu_lock.is_held(path)
    assert first.try_acquire()
    assert artgen_gpu_lock.is_held(path) and not second.try_acquire()
    first.release()
    assert not artgen_gpu_lock.is_held(path) and second.try_acquire()
    second.release()


def test_a_waiter_gets_the_lock_when_it_is_let_go_and_says_once_that_it_waits(tmp_path):
    path = tmp_path / "gpu.lock"
    holder, waiter = artgen_gpu_lock.FileLock(path), artgen_gpu_lock.FileLock(path)
    assert holder.try_acquire()
    waits = []

    def on_wait():
        waits.append(True)
        threading.Timer(0.1, holder.release).start()

    assert waiter.acquire(on_wait=on_wait, poll_s=0.02)
    assert waits == [True]
    waiter.release()


def test_a_cancel_ends_the_wait_and_a_set_one_takes_nothing(tmp_path):
    path = tmp_path / "gpu.lock"
    holder, waiter = artgen_gpu_lock.FileLock(path), artgen_gpu_lock.FileLock(path)
    assert holder.try_acquire()
    cancel = Flag()
    assert not waiter.acquire(cancel, on_wait=lambda: setattr(cancel, "value", True), poll_s=0.02)
    holder.release()
    assert not waiter.acquire(cancel) and not artgen_gpu_lock.is_held(path)


def test_the_lock_of_a_killed_process_is_free_even_with_its_child_alive(tmp_path):
    path = tmp_path / "gpu.lock"
    holder = subprocess.Popen([sys.executable, "-c", HOLDER, str(path)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    try:
        assert holder.stdout.readline().strip() == "held"
        assert artgen_gpu_lock.is_held(path)
        holder.kill()
        holder.wait(timeout=LIMIT_S)
        deadline = time.monotonic() + LIMIT_S  # Windows may take a moment to drop the lock of a dead process
        while artgen_gpu_lock.is_held(path) and time.monotonic() < deadline:
            time.sleep(0.05)
        assert not artgen_gpu_lock.is_held(path)
    finally:
        holder.kill()
        holder.stdin.close()  # ends the child
        holder.stdout.close()
        holder.wait(timeout=LIMIT_S)
