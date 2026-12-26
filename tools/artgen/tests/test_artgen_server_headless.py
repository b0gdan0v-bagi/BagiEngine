"""A built BagiPlayer with the editor against `artgen_server.py serve` (the fake generator, a stand-in Blender): a project of data
orders over the service's own HTTP, accepts what comes back, cancels an order that waits and finds an open one after a restart.

Skipped when that build is missing or has no editor."""

import contextlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))
sys.path.insert(0, str(ARTGEN_DIR.parent / "player" / "tests"))

import app_smoke  # noqa: E402  (puts tools/control on the path)
import artgen_cutout  # noqa: E402
import artgen_gpu_lock  # noqa: E402
import artgen_server  # noqa: E402
import artgen_server_tokens  # noqa: E402
import data_only_smoke  # noqa: E402
import fake_blender  # noqa: E402
import player_smoke  # noqa: E402
from app_process import preset_executable  # noqa: E402
from test_artgen_headless import DEBUG_PRESETS  # noqa: E402

DEADLINE_SECONDS = 60
NAME = "mac"
# Its order is over half of the service's 1 MiB, so the editor sends a body of that size; under it, so no picture is shrunk
STATUE_SIDE = 480
STATUE_ORDER_BYTES = 900_000
HELD = "a held gem"


def player_executable():
    candidates = (preset_executable(preset, "BagiPlayer") for preset in DEBUG_PRESETS)
    return next((path for path in candidates if path.is_file()), None)


class Service:
    """`serve` in a process of its own, with a token issued to it, and what it writes."""

    def __init__(self, folder):
        self.data = folder / "service"
        self.data.mkdir()
        self.log = folder / "service.log"
        self.gpu_lock = folder / "gpu.lock"
        self.blender = fake_blender.install(folder / "blender").program
        self.token = artgen_server_tokens.TokenStore(self.data / artgen_server.TOKENS_FILE).issue(NAME)[0]
        self.process = None
        self.url = ""

    def __enter__(self):
        command = [sys.executable, str(ARTGEN_DIR / "artgen_server.py"), "serve", "--port", "0", "--generator", "fake", "--data",
                   str(self.data), "--blender", str(self.blender)]
        env = {**os.environ, "BAGI_GPU_LOCK": str(self.gpu_lock), "PYTHONUTF8": "1"}
        with open(self.log, "wb") as output:
            self.process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT, env=env)
        deadline = time.monotonic() + DEADLINE_SECONDS
        while not (served := re.search(r"(http://127\.0\.0\.1:\d+)/api/art/v1", self.log.read_text(encoding="utf-8"))):
            assert self.process.poll() is None and time.monotonic() < deadline, self.log.read_text(encoding="utf-8")
            time.sleep(0.05)
        self.url = served[1]
        return self

    def __exit__(self, *_error):
        self.process.terminate()
        try:
            self.process.wait(DEADLINE_SECONDS)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()

    def call(self, path, body=None):
        headers = {"Authorization": f"Bearer {self.token}", "Content-Type": "application/json"}
        data = None if body is None else json.dumps(body).encode("utf-8")
        request = urllib.request.Request(f"{self.url}/api/art/v1{path}", data=data, headers=headers)
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        with opener.open(request, timeout=DEADLINE_SECONDS) as answer:
            return json.loads(answer.read())

    def orders_of(self, subject):
        return [row for row in self.call("/orders")["orders"] if row["subject"] == subject]

    def check_token_unlogged(self):
        """Neither what the service printed nor a file of its data folder holds the token; its own record holds a hash."""
        written = [path for path in self.data.rglob("*") if path.is_file()]
        assert any(path.name == "log" for path in written), "no run left a log to look into"
        for path in [self.log, *written]:
            assert self.token.encode("ascii") not in path.read_bytes(), f"{path} holds the token"


class Project:
    """A copy of the player's empty template, and the editor's folders of one person."""

    def __init__(self, work, exe):
        self.work = work
        self.folder = work / "project"
        shutil.copytree(player_smoke.ENGINE_DIR / "tools" / "player" / "templates" / "empty", self.folder)
        (work / "user").mkdir()
        self.package = app_smoke.Package(exe.parent, exe, player_smoke.ENGINE_DIR, "", work / "user", bundle=False)

    @contextlib.contextmanager
    def editor(self):
        try:
            with data_only_smoke.editor(self.package, self.work, [f"--project={self.folder}"]) as server:
                yield server
        except app_smoke.Skipped as reason:
            pytest.skip(str(reason))


@pytest.fixture
def project(tmp_path, monkeypatch):
    exe = player_executable()
    if exe is None:
        pytest.skip("no Debug BagiPlayer build")
    work = tmp_path.resolve()  # the editor answers with resolved paths
    monkeypatch.setenv("BAGI_PACKAGE_USER_DIR", str(work / "user"))
    monkeypatch.setenv("BAGI_EDITOR_DIR", str(work / "editor"))
    checkout = player_smoke.checkout_files()
    yield Project(work, exe)
    player_smoke.check_checkout_unchanged(checkout, "ordering art in a project")


@pytest.fixture
def service(project):
    with Service(project.work) as running:
        data_only_smoke.sign_in(project.work / "editor", running.url, running.token)
        yield running


def over(server, recipes):
    """The run of the editor once it ended, which has to be with files."""
    order = recipes["order-a-picture-a-sound-or-a-model"]
    run = data_only_smoke.follow_run(server, order, lambda run: run["state"] in ("Done", "Failed", "Cancelled"), "over")["run"]
    assert run["state"] == "Done" and run["variants"], run
    return run


def accept(server, recipes, member, name):
    run = over(server, recipes)
    recipes["accept-a-variant"].run("artgen_accept", {"seed": run["variants"][0]["seed"], "<name>": name}, **{member: "<name>"})


def generate(server, preset, subject):
    server.ask("artgen_generate", {"preset": preset, "subject": subject, "count": 1, "provider": "gpu"})


def record_of(project, name):
    return json.loads((project.folder / "assets" / "artgen" / f"{name}.artgen.json").read_text(encoding="utf-8"))


def test_the_editor_orders_every_kind_from_the_service_and_accepts_it(project, service):
    # A preset of the project with a picture of its own, large enough that the order's body is a large one
    (project.folder / "art").mkdir()
    pixels = os.urandom(3 * STATUE_SIDE * STATUE_SIDE)
    (project.folder / "art" / "statue.png").write_bytes(artgen_cutout.encode_png(STATUE_SIDE, STATUE_SIDE, pixels))
    presets = project.folder / "artgen" / "presets"
    presets.mkdir(parents=True)
    preset = {"preset": 1, "workflow": "trellis2_model", "prompt": "{subject}", "cleanup": {},
              "reference": {"mode": "source", "image": "art/statue.png"}}
    (presets / "statue.json").write_text(json.dumps(preset), encoding="utf-8")

    with project.editor() as server:
        recipes = data_only_smoke.follow(server)
        order = recipes["order-a-picture-a-sound-or-a-model"]
        for made, subject, member, name, _file in data_only_smoke.ART:
            order.run("artgen_generate", {"<preset>": made, "<subject>": subject})
            accept(server, recipes, member, name)
        recipes["a-model-from-a-picture"].run("artgen_generate", {"<subject>": "a red idol", "<image>": "assets/artgen/square.png"})
        accept(server, recipes, "name", "idol")
        generate(server, "statue", "a statue")
        accept(server, recipes, "name", "statue")
        data_only_smoke.check_logs(server)

    for file in ("square.png", "tone.wav", "rig.glb", "idol.glb", "statue.glb"):
        assert (project.folder / "assets" / "artgen" / file).stat().st_size > 0, file
    for name, picture in (("idol", "assets/artgen/square.png"), ("statue", "art/statue.png")):
        reference = record_of(project, name)["reference"]
        assert (reference["mode"], reference["image"]) == ("source", picture)
    statue = service.orders_of("a statue")
    assert len(statue) == 1
    assert (service.data / "orders" / statue[0]["id"] / "order.txt").stat().st_size > STATUE_ORDER_BYTES
    service.check_token_unlogged()


def test_a_waiting_order_is_canceled_and_an_open_one_outlives_the_editor(project, service):
    # Another job holds the GPU, and an order sent past the editor waits for it: what the editor orders stands behind it
    gpu = artgen_gpu_lock.FileLock(service.gpu_lock)
    assert gpu.try_acquire()
    try:
        first = {"app": "other", "count": 1, "key": "first", "preset": "sprite",
                 "order": 'artgen-order: 1\n{"preset": "sprite", "subject": "a rook"}\n'}
        service.call("/orders", first)

        with project.editor() as server:
            recipes = data_only_smoke.follow(server)
            order, cancel = recipes["order-a-picture-a-sound-or-a-model"], recipes["cancel-an-order"]
            generate(server, "sprite", "a gem nobody wants")
            data_only_smoke.follow_run(server, order, lambda run: run.get("ahead") == 1, "in the server's queue")
            cancel.run("artgen_cancel")
            data_only_smoke.follow_run(server, cancel, lambda run: run["state"] == "Cancelled", "cancelled")
            assert [row["state"] for row in service.orders_of("a gem nobody wants")] == ["canceled"]

            generate(server, "sprite", HELD)
            data_only_smoke.follow_run(server, order, lambda run: run.get("ahead") == 1, "in the server's queue")

        with project.editor() as server:
            recipes = data_only_smoke.follow(server)
            order = recipes["order-a-picture-a-sound-or-a-model"]
            data_only_smoke.follow_run(server, order, lambda run: run.get("ahead") == 1, "found again in the server's queue")
            gpu.release()
            accept(server, recipes, "sprite", "held")
            data_only_smoke.check_logs(server)
    finally:
        gpu.release()

    # The restart sent nothing twice
    assert [row["state"] for row in service.orders_of(HELD)] == ["done"]
    assert (project.folder / "assets" / "artgen" / "held.png").is_file()
    service.check_token_unlogged()
