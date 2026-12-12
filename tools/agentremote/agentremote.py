#!/usr/bin/env python3
"""The command line of the remote gateway: bearer tokens and the server on this machine (tools/agentremote/CLAUDE.md, "Running it").

    python3 tools/agentremote/agentremote.py issue --user NAME --port 8765
    python3 tools/agentremote/agentremote.py list
    python3 tools/agentremote/agentremote.py revoke ID
    .venv/bin/python tools/agentremote/agentremote.py serve

`issue`, `list` and `revoke` need the standard library alone; `serve` needs `mcp` (tools/control/requirements.txt). Exit 0; 1 for no live token of that id or a
port that is taken; 2 for a bad argument, a store that cannot be used or no `mcp`.
"""

import argparse
import contextlib
import logging
import socket
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "agentchat"))

from agentchat_tools import SERVER_NAME  # noqa: E402
from agentremote_tokens import MAX_PORT, StoreError, TokenStore  # noqa: E402

# The one address `serve` listens on: opening the gateway to a network is the owner's step, not an option
LISTEN_HOST = "127.0.0.1"
DEFAULT_SERVE_PORT = 8767  # next to the bridge's control and page ports
# agentremote_app.MCP_PATH, which needs `mcp` to be imported; a test holds them together
MCP_PATH = "/mcp"
DEFAULT_STORE = Path(__file__).resolve().parent / "local.tokens.json"
SHUTDOWN_TIMEOUT_S = 5

EXIT_OK = 0
EXIT_FAILED = 1
EXIT_USAGE = 2


def _fail(message: str, code: int) -> int:
    print(f"agentremote: {message}", file=sys.stderr, flush=True)
    return code


def _issue(store: TokenStore, args: argparse.Namespace) -> int:
    token, record = store.issue(args.user, args.host, args.port)
    print(f"token {record.id} of {record.user}, shown this once: {token}")
    print(f'claude mcp add --transport http {SERVER_NAME} http://{LISTEN_HOST}:{DEFAULT_SERVE_PORT}{MCP_PATH} --header "Authorization: Bearer <token>"')
    return EXIT_OK


def _list(store: TokenStore, args: argparse.Namespace) -> int:
    records = store.records()
    if not records:
        print("no tokens")
    for record in records:
        state = "live" if record.revoked is None else f"revoked {record.revoked}"
        editor = "the user's tab" if record.host is None else f"editor {record.host} port {record.port}"
        print(f"{record.id}  {state}  created {record.created}  {editor}  user {record.user}")
    return EXIT_OK


def _revoke(store: TokenStore, args: argparse.Namespace) -> int:
    if not store.revoke(args.id):
        return _fail(f"no live token has the id {args.id!r}", EXIT_FAILED)
    print(f"revoked {args.id}")
    return EXIT_OK


def _serve(store: TokenStore, args: argparse.Namespace) -> int:
    store.records()  # a store that does not parse is said now, not by refusing every request
    # Before the imports below: the SDK configures the root logger itself, at INFO, when nobody has
    logging.basicConfig(level=logging.WARNING, format="%(asctime)s %(name)s %(levelname)s %(message)s")
    logging.getLogger("agentremote").setLevel(logging.INFO)
    try:
        import agentremote_app
        import uvicorn
    except ImportError as error:
        return _fail(f"serve needs `mcp` (no module {error.name}): run it with the repository's .venv (tools/control/requirements.txt)", EXIT_USAGE)
    hosts = [*agentremote_app.LOOPBACK_HOSTS, *args.public_host]
    app = agentremote_app.create_app(store.verify, allowed_hosts=hosts, allowed_origins=args.origin)
    try:
        listener = socket.create_server((args.host, args.port))
    except OSError as error:
        return _fail(f"cannot listen on {args.host}:{args.port}: {error.strerror or error}", EXIT_FAILED)
    print(f"serving http://{args.host}:{listener.getsockname()[1]}{agentremote_app.MCP_PATH} (Ctrl+C stops it)", flush=True)
    # The access log would name every request; the gateway has a line per tool call
    config = uvicorn.Config(app, log_config=None, access_log=False, lifespan="on", timeout_graceful_shutdown=SHUTDOWN_TIMEOUT_S)
    with listener, contextlib.suppress(KeyboardInterrupt):  # uvicorn raises the signal again once it has shut down
        uvicorn.Server(config).run(sockets=[listener])
    return EXIT_OK


def _listen_host(text: str) -> str:
    if text != LISTEN_HOST:
        raise argparse.ArgumentTypeError(f"the gateway listens on {LISTEN_HOST} only, not on {text!r}")
    return text


def _listen_port(text: str) -> int:
    if not text.isdecimal() or int(text) > MAX_PORT:
        raise argparse.ArgumentTypeError(f"a port is 0 (a free one) to {MAX_PORT}, not {text!r}")
    return int(text)


def _origin(text: str) -> str:
    return text.rstrip("/")  # a browser's Origin has no path


def _public_host(text: str) -> str:
    """The name of a `Host` header as the gateway compares it: no scheme, path or port, and an IPv6 address in brackets."""
    bracketed = text.startswith("[") and text.endswith("]")
    if not text or any(mark in text for mark in "/@ ") or (":" in text and not bracketed):
        raise argparse.ArgumentTypeError(f"a host is a name alone, without a scheme or a port, not {text!r}")
    return text


def _parser() -> argparse.ArgumentParser:
    store = argparse.ArgumentParser(add_help=False)
    store.add_argument("--store", type=Path, default=DEFAULT_STORE, help="the token file (default %(default)s)")
    parser = argparse.ArgumentParser(prog="agentremote", description="The agent's tools over MCP Streamable HTTP: tokens and the server.")
    commands = parser.add_subparsers(dest="command", required=True)

    issue = commands.add_parser("issue", parents=[store], help="make a token that reaches one editor")
    issue.add_argument("--user", required=True, help="whom the token is for")
    issue.add_argument("--port", type=int, required=True, help="the control port of the editor, or of the bridge a web page is linked to")
    issue.add_argument("--host", default=LISTEN_HOST, help="its loopback host (default %(default)s)")
    issue.set_defaults(run=_issue)

    commands.add_parser("list", parents=[store], help="the tokens, without the tokens themselves").set_defaults(run=_list)

    revoke = commands.add_parser("revoke", parents=[store], help="end a token; holds from the next request")
    revoke.add_argument("id")
    revoke.set_defaults(run=_revoke)

    serve = commands.add_parser("serve", parents=[store], help="serve the tools on this machine")
    serve.add_argument("--port", type=_listen_port, default=DEFAULT_SERVE_PORT, help="default %(default)s")
    serve.add_argument("--host", type=_listen_host, default=LISTEN_HOST, help="only %(default)s is accepted")
    serve.add_argument("--origin", type=_origin, action="append", default=[], metavar="URL", help="a browser origin to admit; repeatable (default: none)")
    serve.add_argument(
        "--public-host",
        type=_public_host,
        action="append",
        default=[],
        metavar="NAME",
        help="a Host to admit besides the loopback, for a TLS front on this machine; repeatable",
    )
    serve.set_defaults(run=_serve)
    return parser


def main(argv: list[str] | None = None) -> int:
    args = _parser().parse_args(argv)
    try:
        return args.run(TokenStore(args.store), args)
    except (StoreError, OSError) as error:
        return _fail(str(error), EXIT_USAGE)


if __name__ == "__main__":
    sys.exit(main())
