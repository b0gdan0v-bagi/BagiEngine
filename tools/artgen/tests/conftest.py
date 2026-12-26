"""The safety net of the whole suite: no test reaches Gemini, reads this machine's key or settings, or writes its spend ledger. A
developer's environment may hold a real key, and a paid call costs money."""

import socket
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import artgen_spend  # noqa: E402
import comfyui_check  # noqa: E402
from fake_gemini import FakeGemini  # noqa: E402

KEY_VARIABLES = ("GEMINI_API_KEY", "GOOGLE_API_KEY")
PROXY_VARIABLES = ("http_proxy", "https_proxy", "all_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "NO_PROXY")
CLOUD_DOMAIN = "googleapis.com"


@pytest.fixture(autouse=True)
def no_cloud(tmp_path_factory, monkeypatch):
    for name in KEY_VARIABLES + PROXY_VARIABLES:
        monkeypatch.delenv(name, raising=False)
    # No proxy, the system's neither: a proxy would look the name up itself, past the guard below
    monkeypatch.setenv("no_proxy", "*")
    machine = tmp_path_factory.mktemp("machine")
    monkeypatch.setattr(comfyui_check, "LOCAL_SETTINGS", machine / "local.json")
    monkeypatch.setattr(artgen_spend, "LEDGER_FILE", machine / "spend.json")
    # The CI's model store is under the runner's home, and nothing there is ever removed
    monkeypatch.setenv("BAGI_CI_HOME", str(machine / "bagi-ci"))
    # A test's run neither waits for a real art job of this machine nor makes one wait
    monkeypatch.setenv("BAGI_GPU_LOCK", str(machine / "gpu.lock"))
    look_up = socket.getaddrinfo

    def refuse_the_cloud(host, *args, **kwargs):
        name = host.decode("ascii", "replace") if isinstance(host, bytes) else str(host)
        if name.rstrip(".").lower().endswith(CLOUD_DOMAIN):
            raise OSError(f"a test may not connect to {name}")
        return look_up(host, *args, **kwargs)

    monkeypatch.setattr(socket, "getaddrinfo", refuse_the_cloud)


@pytest.fixture
def gemini_server():
    server = FakeGemini()
    yield server
    server.close()
