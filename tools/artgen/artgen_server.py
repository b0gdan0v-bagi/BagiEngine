"""
The generation service of the machine with the GPU: it serves the order API the editor's "My GPU machine" talks to, and issues its
tokens (tools/artgen/server/CLAUDE.md). Standard library only.

    python3 tools/artgen/artgen_server.py token issue --name NAME [--kind order|choose]
    python3 tools/artgen/artgen_server.py token list
    python3 tools/artgen/artgen_server.py token revoke ID
    python3 tools/artgen/artgen_server.py serve [--port N] [--url URL] [--blender PATH] [--generator comfyui|fake] [--keep-days N]
                                                 [--origin URL]
    python3 tools/artgen/artgen_server.py autostart install [the flags of serve] | remove | status

Every command takes `--data DIR`, the service's folder (default `~/.bagi-artgen-server`).
"""

import argparse
import functools
import os
import re
import signal
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import artgen_gpu_lock  # noqa: E402
import artgen_server_autostart as autostart  # noqa: E402
import artgen_server_http  # noqa: E402
import artgen_server_orders as orders  # noqa: E402
import artgen_server_run  # noqa: E402
import artgen_server_tokens  # noqa: E402

DEFAULT_PORT = 8791
DEFAULT_DATA_NAME = ".bagi-artgen-server"
TOKENS_FILE = "tokens.json"
SERVICE_LOCK = "server.lock"
EXIT_OK = 0
EXIT_FAILED = 1
# What a browser sends as `Origin`: a scheme and a host, no path
ORIGIN = re.compile(r"https?://[^/\s?#*@]+")


def _tokens(data):
    return artgen_server_tokens.TokenStore(Path(data) / TOKENS_FILE)


def _token(args):
    tokens = _tokens(args.data)
    if args.action == "issue":
        token, record = tokens.issue(args.name, args.kind)
        print(f"token of '{record.name}' ({record.kind}, id {record.id}), shown only now:\n{token}")
    elif args.action == "revoke":
        if not tokens.revoke(args.id):
            print(f"error: no token in use has the id {args.id!r}", file=sys.stderr)
            return EXIT_FAILED
        print(f"revoked {args.id}")
    else:
        for record in tokens.records():
            revoked = f"  revoked {record.revoked}" if record.revoked else ""
            print(f"{record.id}  {record.name}  {record.kind}  issued {record.created}{revoked}")
    return EXIT_OK


def _serve_flags(args):
    """The flags of `serve` that say what `args` says, for a command that runs from another folder: paths are made absolute."""
    flags = []
    if Path(args.data).resolve() != (Path.home() / DEFAULT_DATA_NAME).resolve():
        flags += ["--data", os.path.abspath(args.data)]
    if args.port != DEFAULT_PORT:
        flags += ["--port", str(args.port)]
    if args.url:
        flags += ["--url", args.url]
    if args.blender:
        # A name that is no file here is left to be looked up as `serve` looks it up
        flags += ["--blender", os.path.abspath(args.blender) if Path(args.blender).exists() else args.blender]
    if args.generator != "comfyui":
        flags += ["--generator", args.generator]
    if args.keep_days != orders.DEFAULT_KEEP_DAYS:
        flags += ["--keep-days", str(args.keep_days)]
    for origin in args.origin:
        flags += ["--origin", origin]
    return flags


def _autostart(args):
    if args.action == "install":
        command = autostart.install(Path(__file__).resolve(), _serve_flags(args))
        print(f"the service starts at your next logon:\n{command}")
    elif args.action == "remove":
        print("removed; a service that runs now goes on" if autostart.remove() else "autostart was not installed")
    else:
        command = autostart.installed()
        print(f"installed:\n{command}" if command else "not installed")
    return EXIT_OK


def _interrupt(*_signal):
    raise KeyboardInterrupt


def serve(args):
    data = Path(args.data)
    data.mkdir(mode=0o700, parents=True, exist_ok=True)
    if os.name != "nt":
        data.chmod(0o700)  # `mkdir` leaves the mode of a folder that is already there
    # Two queues over one folder would run each other's orders
    lock = artgen_gpu_lock.FileLock(data / SERVICE_LOCK)
    if not lock.try_acquire():
        print(f"error: another service runs with the data folder {data}", file=sys.stderr)
        return EXIT_FAILED
    try:
        store = orders.OrderStore(data, args.keep_days)
        machine = functools.partial(artgen_server_http.machine_state, args.generator, args.url)
        api = artgen_server_http.Api(store, _tokens(data), machine, args.origin)
        # Listens before the queue starts: a port that is taken leaves every order as it is
        with artgen_server_http.Server(args.port, api) as server:
            runner = artgen_server_run.Runner(store, generator=args.generator, url=args.url, blender=args.blender)
            runner.start()
            try:
                for name in ("SIGTERM", "SIGBREAK"):
                    if hasattr(signal, name):
                        signal.signal(getattr(signal, name), _interrupt)
                print(f"serving http://{artgen_server_http.HOST}:{server.server_address[1]}{artgen_server_http.BASE}, data in {data}",
                      flush=True)
                server.serve_forever()
            except KeyboardInterrupt:
                print("stopping", flush=True)
            finally:
                runner.stop()
    finally:
        lock.release()
    return EXIT_OK


def _origin(text):
    origin = text.removesuffix("/").lower()
    if not ORIGIN.fullmatch(origin):
        raise argparse.ArgumentTypeError(f"{text!r} is no origin of a page: http(s)://host[:port]")
    return origin


def _parser():
    parser = argparse.ArgumentParser(description="The generation service of the machine with the GPU.")
    data = argparse.ArgumentParser(add_help=False)
    data.add_argument("--data", default=str(Path.home() / DEFAULT_DATA_NAME), help="the service's folder (default: %(default)s)")
    commands = parser.add_subparsers(dest="command", required=True)

    token = commands.add_parser("token", help="issue, list and revoke tokens").add_subparsers(dest="action", required=True)
    issue = token.add_parser("issue", parents=[data], help="a new token, printed once")
    issue.add_argument("--name", required=True, help="whose the orders are: 1 to 64 of A-Z a-z 0-9 _ . -")
    issue.add_argument("--kind", default=artgen_server_tokens.ORDER, choices=artgen_server_tokens.KINDS,
                       help="order: orders, and sees its own; choose: sees and chooses among all, orders nothing (default: %(default)s)")
    token.add_parser("list", parents=[data], help="the tokens, without their secrets")
    token.add_parser("revoke", parents=[data], help="ends a token, also under a running service").add_argument("id")

    flags = argparse.ArgumentParser(add_help=False)
    flags.add_argument("--port", type=int, default=DEFAULT_PORT, help="0 takes a free one (default: %(default)s)")
    flags.add_argument("--url", help="the ComfyUI address of the runs (default: COMFYUI_URL, local.json, the local one)")
    flags.add_argument("--blender", help="the Blender of model runs (default: the one found)")
    flags.add_argument("--generator", default="comfyui", choices=["comfyui", "fake"])
    flags.add_argument("--keep-days", type=int, default=orders.DEFAULT_KEEP_DAYS,
                       help="how long a finished order is kept (default: %(default)s)")
    flags.add_argument("--origin", type=_origin, action="append", default=[],
                       help="a web page elsewhere that may call the API from a browser (repeatable)")
    commands.add_parser("serve", parents=[data, flags], help="serves the order API on the loopback and runs the orders")

    start = commands.add_parser("autostart", help="starts the service at your Windows logon").add_subparsers(dest="action",
                                                                                                           required=True)
    start.add_parser("install", parents=[data, flags], help="'serve' with these flags at every logon, without a window")
    start.add_parser("remove", parents=[data], help="no start at logon any more")
    start.add_parser("status", parents=[data], help="what the logon runs")
    return parser


def main(argv=None):
    args = _parser().parse_args(argv)
    handler = {"serve": serve, "token": _token, "autostart": _autostart}[args.command]
    try:
        if args.command == "serve" and sys.stdout is None:
            autostart.log_to_file(args.data)
        return handler(args)
    except (artgen_server_tokens.TokenError, autostart.AutostartError, OSError, OverflowError) as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_FAILED


if __name__ == "__main__":
    sys.exit(main())
