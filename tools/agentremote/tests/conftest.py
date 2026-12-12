import sys
import threading
import time
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
# The fake control server of the control tools' own tests, shared as it is
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "control"))
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "control" / "tests"))

WAIT_S = 30.0


@pytest.fixture
def serve_app():
    """Serves an ASGI app under uvicorn on a free loopback port for the length of the test and answers the URL of its MCP path."""
    uvicorn = pytest.importorskip("uvicorn")
    running = []

    def start(app) -> str:
        config = uvicorn.Config(app, host="127.0.0.1", port=0, log_config=None, access_log=False, lifespan="on", timeout_graceful_shutdown=5)
        server = uvicorn.Server(config)
        thread = threading.Thread(target=server.run, daemon=True)
        thread.start()
        running.append((server, thread))
        deadline = time.monotonic() + WAIT_S
        while not server.started:
            assert thread.is_alive() and time.monotonic() < deadline, "the server did not start"
            time.sleep(0.01)
        return f"http://127.0.0.1:{server.servers[0].sockets[0].getsockname()[1]}/mcp"

    yield start
    for server, thread in running:
        server.should_exit = True
        thread.join(WAIT_S)
