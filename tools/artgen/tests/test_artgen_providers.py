"""Several providers behind one bridge and one command line: what the poll lists, which generator a request runs on, a status that
takes long, and `artgen.py status --provider`."""

import json
import sys
import threading
import time
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen  # noqa: E402
import artgen_bridge  # noqa: E402
import artgen_providers  # noqa: E402
from artgen_generators import FakeGenerator, GeneratorState, GeneratorStatus  # noqa: E402
from test_artgen import StubGenerator, game, stub  # noqa: E402,F401
from test_artgen_bridge import WAIT_LIMIT_S, FakeEditor, run_until  # noqa: E402


class LocalGenerator(FakeGenerator):
    """A fake that runs ComfyUI's presets only, so a second provider has a generator of its own beside it."""

    name = "comfyui"

    def serves(self, provider):
        return provider == self.name


class KeylessGenerator(StubGenerator):
    def status(self):
        return GeneratorStatus(GeneratorState.NO_KEY, "set STUB_KEY", {"model": "stub-model"})


def both(local, other):
    return artgen_providers.Providers([local, other])


def finished(editor):
    return lambda: editor.run["state"] not in ("Queued", "Running")


def test_the_poll_lists_every_provider_beside_the_state_of_comfyui(stub, game):
    editor = FakeEditor(game)
    bridge = artgen_bridge.Bridge(editor, both(LocalGenerator(), KeylessGenerator()), log=lambda *a: None)
    bridge.tick()
    bridge.tick()
    poll = editor.polls[-1]
    assert (poll["state"], poll["reason"], poll["generator"]) == (GeneratorState.READY, "", "comfyui 1")
    comfy, keyless = poll["providers"]
    assert (comfy["name"], comfy["state"], comfy["inputs"]) == ("comfyui", "ready", {})
    assert comfy["capabilities"]["localSetup"] is True and "sizes" not in comfy["capabilities"] and "model" not in comfy
    assert keyless == {
        "name": "stub", "title": "Stub", "state": "no_key", "reason": "set STUB_KEY", "model": "stub-model", "workflows": False,
        "capabilities": {"kinds": ["image"], "referenceModes": [], "referenceWeight": False, "maxReferences": 0, "negative": False,
                         "seedReproduces": False, "alphaOutput": False, "localSetup": False, "sizes": [[64, 64], [128, 64]]},
        "inputs": {"width": {"default": 64}, "height": {"default": 64}, "style": {"default": "flat", "choices": ["flat", "carved"]}},
    }
    presets = {p["name"]: p for p in poll["presets"]}
    assert presets["stubbed"]["provider"] == "stub" and presets["wood"]["provider"] == "comfyui"
    json.dumps(poll)


def test_the_one_fake_stands_for_every_provider(stub, game):
    editor = FakeEditor(game)
    bridge = artgen_bridge.Bridge(editor, artgen_providers.make_providers("fake"), log=lambda *a: None)
    bridge.tick()
    assert [(p["name"], p["state"]) for p in editor.polls[-1]["providers"]] == [("comfyui", "ready"), ("gemini", "ready"), ("stub", "ready")]


def test_a_request_runs_on_the_generator_of_its_presets_provider(stub, game):
    editor = FakeEditor(game)
    local = LocalGenerator()
    bridge = artgen_bridge.Bridge(editor, both(local, stub), log=lambda *a: None)
    bridge.tick()
    editor.request("stubbed", "rook", count=1, seed=4)
    run_until(bridge, editor, finished(editor))
    assert editor.run["state"] == "Done", editor.run["error"]
    assert len(stub.jobs) == 1 and local.jobs == []
    editor.request("wood", "knight", count=1, seed=5)
    run_until(bridge, editor, finished(editor))
    assert editor.run["state"] == "Done", editor.run["error"]
    assert len(stub.jobs) == 1 and len(local.jobs) == 1


def test_a_preset_of_a_provider_without_a_generator_fails_the_run(stub, game):
    editor = FakeEditor(game)
    local = LocalGenerator()
    bridge = artgen_bridge.Bridge(editor, local, log=lambda *a: None)
    bridge.tick()
    editor.request("stubbed", "rook", count=1)
    run_until(bridge, editor, finished(editor))
    assert editor.run["error"] == "the service has no generator for the provider 'stub'" and local.jobs == []


def test_a_slow_status_does_not_stall_the_poll_and_is_reported_when_it_comes(stub, game, monkeypatch):
    monkeypatch.setattr(artgen_bridge, "STATUS_WAIT_S", 0.05)
    release = threading.Event()
    asked = []

    class SlowGenerator(StubGenerator):
        def status(self):
            asked.append(threading.current_thread())
            assert release.wait(WAIT_LIMIT_S)
            return GeneratorStatus(GeneratorState.QUOTA, "no more today")

    now = [0.0]
    editor = FakeEditor(game)
    bridge = artgen_bridge.Bridge(editor, both(LocalGenerator(), SlowGenerator()), clock=lambda: now[0], log=lambda *a: None)
    started = time.monotonic()
    for _ in range(3):
        bridge.tick()
        now[0] += artgen_bridge.STATUS_REFRESH_S
    assert time.monotonic() - started < WAIT_LIMIT_S / 2, "the poll waited for the status"
    assert len(editor.polls) == 3 and len(asked) == 1, "one question at a time"
    assert asked[0] is not threading.current_thread()
    assert editor.polls[-1]["state"] == "ready", "the other provider is not held back"
    slow = editor.polls[-1]["providers"][1]
    assert (slow["state"], slow["reason"]) == ("offline", "the status is not known yet")
    release.set()
    asked[0].join(WAIT_LIMIT_S)
    now[0] += artgen_bridge.STATUS_REFRESH_S
    bridge.tick()
    assert editor.polls[-1]["providers"][1]["state"] == "quota"


def test_a_status_that_raises_is_reported_and_the_poll_goes_on(game):
    class BrokenGenerator(LocalGenerator):
        def status(self):
            raise ValueError("bad answer")

    editor = FakeEditor(game)
    bridge = artgen_bridge.Bridge(editor, BrokenGenerator(), log=lambda *a: None)
    bridge.tick()
    assert (editor.polls[-1]["state"], editor.polls[-1]["reason"]) == ("offline", "ValueError: bad answer")


def test_the_bridge_ignores_an_event_it_does_not_know(game, monkeypatch):
    generate = artgen_bridge.artgen_service.generate

    def chatty(request, generator, on_progress=None, cancel=None, **keys):
        on_progress({"kind": "something_new"})
        return generate(request, generator, on_progress, cancel, **keys)

    monkeypatch.setattr(artgen_bridge.artgen_service, "generate", chatty)
    editor = FakeEditor(game)
    bridge = artgen_bridge.Bridge(editor, FakeGenerator(), log=lambda *a: None)
    bridge.tick()
    editor.request("wood", "knight", count=1)
    run_until(bridge, editor, finished(editor))
    assert editor.run["state"] == "Done", editor.run["error"]


@pytest.mark.parametrize("state, comfy_code, other_code", [
    (GeneratorState.READY, artgen.EXIT_OK, artgen.EXIT_OK),
    (GeneratorState.NOT_RUNNING, artgen.EXIT_FAILED, artgen.EXIT_FAILED),
    (GeneratorState.NOT_INSTALLED, artgen.EXIT_NOT_INSTALLED, artgen.EXIT_FAILED),
    (GeneratorState.NO_KEY, artgen.EXIT_FAILED, artgen.EXIT_FAILED),
])
def test_cli_status_is_of_the_named_provider_and_comfyui_by_default(stub, monkeypatch, capsys, state, comfy_code, other_code):
    local, other = LocalGenerator(state=state), StubGenerator()
    other.status = lambda: GeneratorStatus(state)
    monkeypatch.setattr(artgen_providers, "make_providers", lambda kind, url: both(local, other))
    assert artgen.main(["status"]) == comfy_code
    assert capsys.readouterr().out.startswith(f"comfyui: {state}")
    assert artgen.main(["status", "--provider", "stub"]) == other_code
    assert capsys.readouterr().out.startswith(f"stub: {state}")


def test_cli_status_refuses_an_unknown_provider(capsys):
    assert artgen.main(["status", "--generator", "fake", "--provider", "nope"]) == artgen.EXIT_FAILED
    assert "--provider: no provider 'nope'" in capsys.readouterr().err


def test_cli_generate_picks_the_provider_from_the_preset(stub, game, tmp_path, monkeypatch, capsys):
    local = LocalGenerator()
    monkeypatch.setattr(artgen_providers, "make_providers", lambda kind, url: both(local, stub))
    common = ["generate", "--game-root", str(game), "--subject", "rook", "--count", "1", "--seed", "2", "--out", str(tmp_path / "o")]
    assert artgen.main(common + ["--preset", "stubbed"]) == artgen.EXIT_OK
    assert len(stub.jobs) == 1 and local.jobs == []
    monkeypatch.setattr(artgen_providers, "make_providers", lambda kind, url: artgen_providers.Providers([local]))
    assert artgen.main(common + ["--preset", "stubbed"]) == artgen.EXIT_FAILED
    assert "no generator for the provider 'stub'" in capsys.readouterr().err
