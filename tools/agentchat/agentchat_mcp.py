#!/usr/bin/env python3
"""The agent's tool server: an MCP server (stdio) over the editor's control API, started by the model's program (tools/agentchat/CLAUDE.md,
"The agent's tools").

    python3 tools/agentchat/agentchat_mcp.py --host 127.0.0.1 --port 8765

It serves exactly the tools of agentchat_tools.py. The content tools are those of tools/control/bagi_mcp.py, called as they are, over a
control connection of their own named `agentchat`, made at the first call (the editor may start later) and again after a loss. The server
ends when its input closes, and the editor rolls back an edit group left open by a connection that ends.
"""

import argparse
import functools
import sys
import threading
from pathlib import Path
from typing import Any, Callable

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

import bagi_mcp  # noqa: E402
from agentchat_tools import CONTENT_TOOLS, SERVER_NAME  # noqa: E402
from bagi_control_client import DEFAULT_HOST, DEFAULT_PORT, ConnectionClosed, ControlError, HandshakeError  # noqa: E402
from bagi_session import GameSession, SessionError  # noqa: E402
from mcp.server.mcpserver import MCPServer  # noqa: E402
from mcp.server.mcpserver.exceptions import ToolError  # noqa: E402

# What the editor's activity journal calls this connection
CLIENT_NAME = "agentchat"

INSTRUCTIONS = """\
Edits the content of a running BagiEngine editor (the scene, node files, screens, configs, the sprite library) through its control API.
Read first (scene_snapshot, doc_open, doc_snapshot), then edit_begin, the edits, content_validate, edit_commit.
"""

NOT_REACHABLE = "the editor is not reachable at {host}:{port} ({reason}); start the editor with --control, then try again"


class EditorLink:
    """The control connection of the tool server, made when a tool first needs it."""

    def __init__(self, host: str, port: int) -> None:
        self.host = host
        self.port = port
        self.session = GameSession(client_name=CLIENT_NAME)
        self._lock = threading.Lock()

    def ensure_connected(self) -> None:
        """Connects when there is no connection (never made, or dropped by a loss); an editor that is not there is a ToolError that says what to do."""
        with self._lock:
            if self.session.is_connected:
                return
            try:
                self.session.connect(self.host, self.port)
            except (SessionError, ControlError, HandshakeError, ConnectionClosed, OSError) as error:
                raise ToolError(NOT_REACHABLE.format(host=self.host, port=self.port, reason=error)) from error

    def wrap(self, tool: Callable[..., Any]) -> Callable[..., Any]:
        """The tool with the link made first. It keeps the signature and the docstring, so the model sees the schema of bagi_mcp."""

        @functools.wraps(tool)
        def wrapper(*args: Any, **kwargs: Any) -> Any:
            self.ensure_connected()
            return tool(*args, **kwargs)

        return wrapper


def make_server(host: str, port: int) -> tuple[MCPServer, EditorLink]:
    """The server and its link. The tools of bagi_mcp read its module-level `session`, so it is replaced by the link's own."""
    link = EditorLink(host, port)
    bagi_mcp.session = link.session
    server = MCPServer(SERVER_NAME, instructions=INSTRUCTIONS)
    for name in CONTENT_TOOLS:
        server.add_tool(link.wrap(getattr(bagi_mcp, name)), name=name)
    return server, link


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="The agent's tool server over the editor's control API")
    parser.add_argument("--host", default=DEFAULT_HOST)
    parser.add_argument("--port", type=int, default=DEFAULT_PORT)
    arguments = parser.parse_args(argv)
    server, link = make_server(arguments.host, arguments.port)
    try:
        server.run()
    finally:
        link.session.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
