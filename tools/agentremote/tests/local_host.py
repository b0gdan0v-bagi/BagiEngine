#!/usr/bin/env python3
"""The reference host of the gateway, for this machine only: what a site does around it (tools/agentremote/CLAUDE.md, "Mounting"), with a sign-in that
signs everyone in as one user. **It is no server for anyone else**: whoever reaches it is that user, so it listens on the loopback alone.

    .venv/bin/python tools/agentremote/tests/local_host.py --dist build/web-editor-dist [--port N]

One uvicorn process serves the dist of a web editor build (tools/web/package.py) with the COOP / COEP headers and mounts the gateway beside it. It prints,
one `name: value` a line, the page to open, the MCP URL and one token that reaches that page's tab; the token lives in a temp folder and ends with the
program. Ctrl+C or SIGTERM stops it. Needs `mcp` and `websockets` (tools/control/requirements.txt); exit 2 without them or without a dist.
"""

import argparse
import contextlib
import logging
import signal
import socket
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from agentremote_tokens import TokenStore  # noqa: E402

LISTEN_HOST = "127.0.0.1"
PAGE_HOSTS = (LISTEN_HOST, "localhost")  # the names the page may be opened by
LOCAL_USER = "local"
PAGE_QUERY = "?control=host"
# A threaded page shares its wasm memory through a SharedArrayBuffer, which a browser gives only to an isolated one (tools/web/serve.py)
ISOLATION_HEADERS = ((b"cross-origin-opener-policy", b"same-origin"), (b"cross-origin-embedder-policy", b"require-corp"))
SHUTDOWN_TIMEOUT_S = 5
EXIT_USAGE = 2


def _isolated(app):
    """The dist folder as the page needs it. It takes no WebSocket: the link is under the gateway's mount alone."""

    async def serve(scope, receive, send):
        if scope["type"] == "websocket":
            await receive()
            return await send({"type": "websocket.close"})

        async def with_headers(message):
            if message["type"] == "http.response.start":
                message = {**message, "headers": [*message["headers"], *ISOLATION_HEADERS]}
            await send(message)

        await app(scope, receive, with_headers)

    return serve


def _host_app(dist: Path, store: TokenStore, port: int):
    import agentremote_app
    from starlette.applications import Starlette
    from starlette.routing import Mount
    from starlette.staticfiles import StaticFiles

    origins = [f"http://{name}:{port}" for name in PAGE_HOSTS]
    gateway = agentremote_app.create_app(store.verify, session=lambda scope: LOCAL_USER, allowed_origins=origins)

    @contextlib.asynccontextmanager
    async def lifespan(_):
        async with gateway.run():  # a mounted app gets no lifespan events of its own
            yield

    routes = [Mount(agentremote_app.MOUNT_PATH, app=gateway), Mount("/", app=_isolated(StaticFiles(directory=dist, html=True)))]
    return Starlette(routes=routes, lifespan=lifespan)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="local_host", description="The gateway beside a web editor page, on this machine alone.")
    parser.add_argument("--dist", type=Path, required=True, help="the packaged folder of a web editor build")
    parser.add_argument("--port", type=int, default=0, help="default: a free one")
    args = parser.parse_args(argv)
    if not (args.dist / "index.html").is_file():
        print(f"local_host: no index.html in {args.dist}", file=sys.stderr)
        return EXIT_USAGE

    # Before the SDK sets the root logger up at INFO. The WebSocket library logs every header of an upgrade, the cookie too, at DEBUG
    logging.basicConfig(level=logging.WARNING, format="%(asctime)s %(name)s %(levelname)s %(message)s")
    logging.getLogger("agentremote").setLevel(logging.INFO)
    try:
        import agentremote_app
        import uvicorn
        import websockets  # noqa: F401  (without it uvicorn refuses every upgrade)
    except ImportError as error:
        print(f"local_host: no module {error.name} (tools/control/requirements.txt)", file=sys.stderr)
        return EXIT_USAGE

    # uvicorn raises the signal that stopped it again; as an interrupt it lets the temp folder go
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    with tempfile.TemporaryDirectory() as scratch, socket.create_server((LISTEN_HOST, args.port)) as listener:
        port = listener.getsockname()[1]
        store = TokenStore(Path(scratch) / "tokens.json")
        token, record = store.issue(LOCAL_USER)
        config = uvicorn.Config(
            _host_app(args.dist, store, port),
            log_config=None,
            access_log=False,
            lifespan="on",
            ws_max_size=agentremote_app.TabLimits().page_message_bytes,
            timeout_graceful_shutdown=SHUTDOWN_TIMEOUT_S,
        )
        print(f"page: http://{LISTEN_HOST}:{port}/{PAGE_QUERY}")
        print(f"mcp: http://{LISTEN_HOST}:{port}{agentremote_app.MOUNT_PATH}{agentremote_app.MCP_PATH}")
        print(f"token: {token}")
        print(f"token-id: {record.id}")
        print(f"store: {store.path}", flush=True)
        with contextlib.suppress(KeyboardInterrupt):
            uvicorn.Server(config).run(sockets=[listener])
    return 0


if __name__ == "__main__":
    sys.exit(main())
