"""A built BagiPlayer with the editor against `artgen_server.py serve` (the fake generator, a stand-in Blender): a project of data
orders over the service's own HTTP, accepts what comes back, cancels an order that waits and finds an open one after a restart, and
takes into the Art Inbox what another computer ordered while the editor was closed.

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
        self.tokens = []
        self.token = self.issue()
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

    def issue(self, kind=artgen_server_tokens.ORDER):
        """One more token of the editor's name: another computer's, or with `choose` a web page's."""
        self.tokens.append(artgen_server_tokens.TokenStore(self.data / artgen_server.TOKENS_FILE).issue(NAME, kind)[0])
        return self.tokens[-1]

    def call(self, path, body=None, token=None):
        headers = {"Authorization": f"Bearer {token or self.token}", "Content-Type": "application/json"}
        data = None if body is None else json.dumps(body).encode("utf-8")
        request = urllib.request.Request(f"{self.url}/api/art/v1{path}", data=data, headers=headers)
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        with opener.open(request, timeout=DEADLINE_SECONDS) as answer:
            return json.loads(answer.read())

    def orders_of(self, subject):
        return [row for row in self.call("/orders")["orders"] if row["subject"] == subject]

    def check_token_unlogged(self):
        """Neither what the service printed nor a file of its data folder holds a token; its own record holds a hash."""
        written = [path for path in self.data.rglob("*") if path.is_file()]
        assert any(path.name == "log" for path in written), "no run left a log to look into"
        for path in [self.log, *written]:
            self.check_file(path)

    def check_file(self, path):
        if path.stat().st_size:  # the empty server.lock is held by the running service, and Windows refuses to read it
            self.check_no_token(path.read_bytes(), path)

    def check_no_token(self, content, where):
        assert not any(token.encode("ascii") in content for token in self.tokens), f"{where} holds a token"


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
    return json.loads((project.folder / "assets" / "artgen" / f"{name}.glb.artgen.json").read_text(encoding="utf-8"))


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


def wait_for(read, what):
    """What `read` answers once it is neither empty nor false."""
    deadline = time.monotonic() + DEADLINE_SECONDS
    while not (found := read()):
        assert time.monotonic() < deadline, f"no {what} in {DEADLINE_SECONDS} s"
        time.sleep(data_only_smoke.POLL_SECONDS)
    return found


def test_what_another_computer_ordered_is_chosen_and_accepted_from_the_art_inbox(project, service):
    elsewhere, web_page = service.issue(), service.issue(artgen_server_tokens.CHOOSE)
    order = {"app": project.folder.name, "count": 2, "key": "far", "preset": "sprite",
             "order": 'artgen-order: 1\n{"preset": "sprite", "subject": "a far owl"}\n'}
    remote = service.call("/orders", order, token=elsewhere)["id"]

    def served():
        return service.call(f"/orders/{remote}")

    done = wait_for(lambda: (answer := served())["state"] == "done" and answer, "done order")
    numbers = {row["name"]: str(row["n"]) for row in done["files"]}

    def word_of(number):
        return next(row.get("choice") for row in served()["files"] if str(row["n"]) == number)

    with project.editor() as server:
        recipe = data_only_smoke.Recipe(server, "art", "what-has-arrived")

        def listed():
            orders = recipe.run("artgen_inbox", refresh=True)["orders"]
            # The order is listed from its first file on, so both are waited for
            return next((row for row in orders if row["id"].startswith(f"gpu-{remote}#") and row["count"] == 2), None)

        row = wait_for(listed, "order of two pictures in the inbox")
        assert not row["seen"], row

        def command(name, **argument):
            answer = server.ask("editor_command", {"id": name, **argument})
            assert answer["ran"], answer

        command("view.artInbox")
        shown = server.ask("editor_panels", {"id": "ArtInboxPanel", "bind": "inbox.orders"})
        assert shown["count"] == 1 and "a far owl" in json.dumps(shown["rows"]), shown

        fill = {"<order>": row["id"], "<name>": "owl"}
        first, second = recipe.run("artgen_inbox", fill, order="<order>")["variants"]
        # The panel picks the first variant of an order nobody has chosen from
        command("artInbox.select", argument=row["id"])
        command("artInbox.choose")
        chosen, other = (numbers[Path(variant["path"]).name] for variant in (first, second))
        wait_for(lambda: word_of(chosen) == "chosen", "choice at the service")
        assert word_of(other) is None

        service.call(f"/orders/{remote}/choice", {"files": {other: "rejected"}}, token=web_page)

        def rejected_there():
            variants = server.ask("artgen_inbox", {"order": row["id"], "refresh": True})["variants"]
            return [(variant["chosen"], variant["rejected"]) for variant in variants] == [(True, False), (False, True)]

        wait_for(rejected_there, "word of the web page")
        recipe.run("artgen_accept", {**fill, "seed": first["seed"]}, order="<order>")
        data_only_smoke.check_logs(server)
        service.check_no_token(json.dumps(server.ask("log_since", {"mark": 0})).encode("utf-8"), "the editor's log")

    assert (project.folder / "assets" / "artgen" / "owl.png").stat().st_size > 0
    assert (word_of(chosen), word_of(other)) == ("chosen", "rejected")
    # The login file of the editor is where the token belongs
    for path in project.work.rglob("*"):
        if path.is_file() and path.name != data_only_smoke.LOGIN_FILE:
            service.check_file(path)
    service.check_token_unlogged()


def test_the_art_sources_show_the_service_and_the_default_outlives_the_editor(project, service):
    def gpu_row(answer):
        return next(source for source in answer["sources"] if source["id"] == "gpu")

    gpu = artgen_gpu_lock.FileLock(service.gpu_lock)
    try:
        with project.editor() as server:
            recipe = data_only_smoke.Recipe(server, "art", "choose-where-art-is-made")

            def row_with(accepted):
                return lambda: (row := gpu_row(recipe.run("artgen_sources"))) and accepted(row) and row

            ready = wait_for(row_with(lambda row: row["state"] == "ready" and row["kinds"]), "ready GPU machine")
            assert sorted(ready["kinds"]) == ["audio", "image", "model"]
            assert recipe.run("artgen_sources")["target"] == "comfyui"

            # Another job holds the GPU, so the order waits in the service's queue
            assert gpu.try_acquire()
            order = {"app": "other", "count": 1, "key": "queued", "preset": "sprite",
                     "order": 'artgen-order: 1\n{"preset": "sprite", "subject": "a queued rook"}\n'}
            service.call("/orders", order)
            wait_for(row_with(lambda row: row["state"] == "busy" and row.get("queue") == 1), "held order in the queue")

            assert server.ask("editor_command", {"id": "view.artSources"})["ran"]
            shown = server.ask("editor_panels", {"id": "ArtSourcesPanel", "bind": "sources.rows"})
            assert shown["count"] == 4, shown

            recipe.run("artgen_sources", target="gpu")
            data_only_smoke.check_logs(server)

        with project.editor() as server:
            assert server.ask("artgen_sources")["target"] == "gpu"
            data_only_smoke.check_logs(server)
    finally:
        gpu.release()
    service.check_token_unlogged()
