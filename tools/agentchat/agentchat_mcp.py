#!/usr/bin/env python3
"""The agent's tool server: an MCP server over the editor's control API (tools/agentchat/CLAUDE.md, "The agent's tools"). Run as a program it is the
stdio server that the model's program starts; a network gateway builds the remote profile of it with `build_server`.

    python3 tools/agentchat/agentchat_mcp.py --host 127.0.0.1 --port 8765 --group-label "agent: add a node"

It serves exactly the tools a profile names in agentchat_tools.py. The content tools are those of tools/control/bagi_mcp.py, called as they are,
over a control connection of their own named `agentchat`, made at the first call (the editor may start later) and again after a loss.

The stdio server lives for one turn (the model's program starts it per message), so it owns the turn's edit group (agentchat_group.py): it opens the
group before the first scene write, commits it before `undo`, `redo`, `scene_save`, `doc_save` and `script_run` (the tools of GROUP_ENDING_TOOLS) and when
its input closes, so a turn that was cut short keeps its edits as one step. The model has no group tools. A connection that ends inside its group
without the commit (a killed server) is rolled back by the editor.
"""

import argparse
import base64
import binascii
import functools
import json
import sys
import threading
from contextvars import ContextVar
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Callable

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

import agentchat_artgen  # noqa: E402
import agentchat_files  # noqa: E402
import agentchat_scripts  # noqa: E402
import bagi_guide  # noqa: E402
import bagi_hints  # noqa: E402
import bagi_mcp  # noqa: E402
import bagi_scripts  # noqa: E402
from agentchat_group import DEFAULT_LABEL, TurnGroup  # noqa: E402
from agentchat_tools import (  # noqa: E402
    APP_TOOLS,
    ARTGEN_TOOLS,
    CONTENT_TOOLS,
    CONTEXT_TOOLS,
    GROUP_ENDING_TOOLS,
    GUIDE_TOOLS,
    REMOTE_TOOLS,
    SCENE_WRITE_TOOLS,
    SCRIPT_TOOLS,
    SERVER_NAME,
)
from bagi_control_client import DEFAULT_HOST, DEFAULT_PORT, BagiControlClient, ConnectionClosed, ControlError, HandshakeError  # noqa: E402
from bagi_session import GameSession, SessionError  # noqa: E402
from mcp.server.mcpserver import Image, MCPServer  # noqa: E402
from mcp.server.mcpserver.exceptions import ToolError  # noqa: E402

# What the editor's activity journal calls this connection
CLIENT_NAME = "agentchat"

INSTRUCTIONS = """\
Edits the content of a running BagiEngine editor (the scene, node files, screens, configs, the sprite library) through its control API.
Call guide() first. Read (scene_snapshot, doc_open, doc_snapshot), then the edits, then content_validate. The edits of a turn are one step of the editor's history: the server opens it at your first edit and commits it when the turn ends or before undo, redo and the saves.
Scripts: script_guide (the API, read it first), script_list, script_read, script_write (a Luau file under assets/, on disk at once and outside that step), script_reload, script_log, script_run (plays the scene for a moment, stops it, answers errors and log).
Images come from the editor's art session: generate_image starts a run of a free preset, generate_status shows it, accept_image takes a variant into the sprite library.
Context: editor_selection (what is selected), viewport_screenshot (the Viewport's picture), view_variant (a picture of a variant of the run), game_docs (the game's markdown docs, read only).
"""

NOT_REACHABLE = "the editor is not reachable at {host}:{port} ({reason}); start the editor with --control, then try again"

REMOTE_INSTRUCTIONS = """\
Edits the content of your running BagiEngine editor (the scene, node files, screens, configs, the sprite library) through its control API.
Call guide() first. Read (scene_snapshot, doc_open, doc_snapshot), then the edits, then content_validate. Each write is its own step of the editor's history and undo takes one back; save (scene_save, doc_save) only when asked.
Context: editor_selection (what is selected), viewport_screenshot (the Viewport's picture).
Not served: image generation, the game's files, scripts, edit groups, running the game.
"""

# The scripts of the editor's own server, which does not play the game: both of its instructions say this
_APP_SCRIPTS = "Scripts: script_guide (the API, read it first), script_list, script_read, script_write (a Luau file under assets/, on disk at once and not undone), script_reload, script_log. The game is not run from here: ask the person to press Play, then read script_log."

# The editor's own MCP server, which the editor serves itself (tools/control/export_mcp.py)
APP_INSTRUCTIONS = f"""\
Edits the content of your running BagiEngine editor (the scene, node files, screens, configs, the sprite library) and writes its Luau scripts, through its control API.
Call guide() first. Read (scene_snapshot, doc_open, doc_snapshot), then the edits, then content_validate. Each write is its own step of the editor's history and undo takes one back; save (scene_save, doc_save) only when asked.
{_APP_SCRIPTS}
Context: editor_selection (what is selected), editor_context (what a new todo entry attaches), viewport_screenshot (the Viewport's picture).
Not served: image generation, the game's files, edit groups, running the game.
"""

# The editor's own chat over that server: a turn of the chat is one history step
CHAT_INSTRUCTIONS = f"""\
Edits the content of the running BagiEngine editor (the scene, node files, screens, configs, the sprite library) and writes its Luau scripts, through its control API.
Call guide() first. Read (scene_snapshot, doc_open, doc_snapshot), then the edits, then content_validate. The edits of a turn are one step of the editor's history: the server opens it at your first edit and commits it when the turn ends or before undo, redo and the saves.
{_APP_SCRIPTS}
Context: editor_selection (what is selected), viewport_screenshot (the Viewport's picture).
Not served: image generation, the game's files, running the game.
"""

# No host, port or reason: they are the gateway's own, and the person at the other end can act on none of them
REMOTE_NOT_REACHABLE = (
    "the editor is not reachable: open the project's page and keep it visible (a hidden tab runs no frame), or start the editor with --control, "
    "then try again (a write that was under way may have been applied, so read before repeating it)"
)


@dataclass(frozen=True)
class Profile:
    """What one way of serving the tools differs in. A `remote` client has no end of a turn, so it gets no edit group (an open one would lock the scene
    for everyone), and no long-lived notification stream."""

    tools: tuple[str, ...]
    instructions: str
    not_reachable: str  # may name {host}, {port} and {reason}
    guide: str  # the profile of bagi_guide.py its `guide` tool serves
    remote: bool = False


STDIO = Profile(CONTENT_TOOLS + ARTGEN_TOOLS + SCRIPT_TOOLS + CONTEXT_TOOLS + GUIDE_TOOLS, INSTRUCTIONS, NOT_REACHABLE, bagi_guide.APP)
REMOTE = Profile(REMOTE_TOOLS, REMOTE_INSTRUCTIONS, REMOTE_NOT_REACHABLE, bagi_guide.EDITOR, remote=True)
# What the editor's own server is generated from; no Python program serves it. Like the gateway it sees no end of a turn
APP = Profile(APP_TOOLS, APP_INSTRUCTIONS, NOT_REACHABLE, bagi_guide.APP, remote=True)

# The session of the call that runs in this thread or task
_CALL_SESSION: ContextVar[GameSession | None] = ContextVar("agentchat_call_session", default=None)


class SessionRouter:
    """Stands for `bagi_mcp.session`, the one global its tools read: the session of the running call, else the module's own. Rebinding the global per
    link or per call would let two links of one process reach each other's editors."""

    def __init__(self, own: GameSession) -> None:
        self._own = own

    def __getattr__(self, name: str) -> Any:
        session = _CALL_SESSION.get()
        return getattr(self._own if session is None else session, name)


class EditorLink:
    """The control connection of the tool server to one editor, made when a tool first needs it.

    The model's program may send tool calls together and the SDK runs a tool on a worker thread, but the control connection is one request and
    one answer at a time (BagiControlClient is not thread-safe): every tool holds `lock` for the whole call, so calls queue instead of mixing up ids."""

    def __init__(
        self, host: str, port: int, label: str = DEFAULT_LABEL, profile: Profile = STDIO, client_factory: Callable[..., BagiControlClient] = BagiControlClient
    ) -> None:
        self.host = host
        self.port = port
        self.profile = profile
        self.session = GameSession(client_name=CLIENT_NAME, client_factory=client_factory)
        self.group = None if profile.remote else TurnGroup(self.session.call, label)
        self.lock = threading.RLock()

    def ensure_connected(self) -> None:
        """Connects when there is no connection (never made, or dropped by a loss); an editor that is not there is a ToolError that says what to do."""
        with self.lock:
            if self.session.is_connected:
                return
            try:
                self.session.connect(self.host, self.port)
            except (SessionError, ControlError, HandshakeError, ConnectionClosed, OSError) as error:
                raise ToolError(self.profile.not_reachable.format(host=self.host, port=self.port, reason=error)) from error
            if self.group is not None:
                self.group.forget()  # the editor rolled back the group of a connection that was lost

    def call(self, method: str, params: dict[str, Any]) -> Any:
        """A control call that connects again after a loss, for a tool that has to end what it began."""
        self.ensure_connected()
        return self.session.call(method, params)

    def close(self) -> None:
        """Waits for a tool that is still running."""
        with self.lock:
            self.session.close()


def served(current_link: Callable[[], EditorLink], tool: Callable[..., Any], name: str) -> Callable[..., Any]:
    """The tool as the server serves it: on the link of this call, connected first and, for the tools named in agentchat_tools.py, with the turn's
    group opened or committed first. It keeps the signature and the docstring, so the model sees the schema of the tool."""

    @functools.wraps(tool)
    def wrapper(*args: Any, **kwargs: Any) -> Any:
        link = current_link()
        with link.lock:
            routed = _CALL_SESSION.set(link.session)
            try:
                link.ensure_connected()
                if link.group is not None:
                    if name in SCENE_WRITE_TOOLS:
                        link.group.before_write()
                    elif name in GROUP_ENDING_TOOLS:
                        link.group.before_ending()
                return tool(*args, **kwargs)
            except ToolError as error:
                if link.profile.remote and not link.session.is_connected:  # lost during the call: the reason is about the gateway's side
                    raise ToolError(link.profile.not_reachable) from error
                raise
            finally:
                _CALL_SESSION.reset(routed)

    return wrapper


def reports_refusals(tool: Callable[..., Any]) -> Callable[..., Any]:
    """The tool with every refusal of a rule or of the editor turned into a ToolError that says `code: message` and, for a known code, what to do."""

    @functools.wraps(tool)
    def wrapper(*args: Any, **kwargs: Any) -> Any:
        try:
            return tool(*args, **kwargs)
        except (agentchat_artgen.ToolRefused, ControlError, SessionError, bagi_guide.GuideError) as error:
            raise ToolError(bagi_hints.explain(error)) from error

    return wrapper


def link_call(current_link: Callable[[], EditorLink]) -> Callable[[str, dict[str, Any]], Any]:
    """`call(method, params)` on the link of the running tool call."""
    return lambda method, params: current_link().session.call(method, params)


def make_artgen_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The three art tools over the link's control calls. The logic and every refusal are in agentchat_artgen.py; these only name them for the model."""

    call = link_call(current_link)

    @reports_refusals
    def generate_image(preset: str, subject: str, count: int = agentchat_artgen.MAX_COUNT, seed: int | None = None) -> dict[str, Any]:
        """Starts a run of images of a named preset of generate_status that is free (`free: true`, kind `image`); it never spends money.

        subject: what to draw, at most 500 characters. count: how many variants, 1 to 4. seed: optional, the same seed repeats a result.
        Answers {started, run} at once; follow the run with generate_status. The art service must be connected: when it is not, the person starts it in
        the Generate panel. A run of the person's own in work is never cancelled (the editor answers artgen_busy).
        """
        return agentchat_artgen.generate_image(call, preset, subject, count, seed)

    @reports_refusals
    def generate_status(wait_seconds: float = 0) -> dict[str, Any]:
        """The art service, the presets (name, kind, `free`) and the run in work or the last one: {service, presets, run}.

        run: {id, state (Idle, Queued, Running, Done, Failed, Cancelled), preset, subject, count, image, step, steps, error, variants: [{seed, path, kind}]},
        or null when there was none. wait_seconds (at most 20) waits for a queued or running run to end, looking once a second; this call blocks until then, and every other tool waits for it.
        """
        return agentchat_artgen.generate_status(call, wait_seconds)

    @reports_refusals
    def accept_image(seed: int, sprite: str, replace: bool = False) -> dict[str, Any]:
        """Takes the variant `seed` of the finished run into the game as the sprite `sprite` (1 to 64 of A-Z a-z 0-9 _ -); only when the person asked for it.

        It writes the image into the game's assets and the sprite library; it does not put it on a node. An existing sprite of that name is refused unless
        replace is true. Answers {sprite, texturePath, width, height}.
        """
        return agentchat_artgen.accept_image(call, seed, sprite, replace)

    return {"generate_image": generate_image, "generate_status": generate_status, "accept_image": accept_image}


def make_script_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The script tools over the link's control calls; the logic is bagi_scripts.py's and agentchat_scripts.py's."""

    call = link_call(current_link)

    @reports_refusals
    def script_guide(type: str = "") -> str:
        """The guide of the Luau script API of this game; read it before you write a script.

        With no type: how a script runs, a worked example, and the roots, global events and components this game has, with their fields.
        type: one type of that list (or one its annotations name), for the types of its fields and its methods, its ancestors' too.
        """
        return bagi_scripts.script_guide(call, type)

    @reports_refusals
    def script_run(frames: int = agentchat_scripts.DEFAULT_FRAMES, clicks: list[str] | None = None, watch: list[dict[str, Any]] | None = None) -> dict[str, Any]:
        """Checks the scripts by running the game in the editor for a moment: Play, a few frames, the clicks, `frames` frames, Stop. It always stops.

        frames: 1 to 600, default 120 (two seconds; in an editor with a window they are frames of the real clock, so what grows with time is only
        near that). clicks: at most 8 names of visible buttons, as the elements of the scene's canvases are named, pressed one after another
        before the frames. watch: at most 16 of {node, component, path}, fields read at the end of the run as scene_get reads them.
        Answers {frames, errors: [{node, script, error}], watched: [{node, component, path, value}], log: [{level, message}], dropped}: errors are the
        script components that failed, log what scripts printed and their errors, dropped how many lines are left out; `unchecked` counts script
        components over the limit, whose errors are only in the log.
        Stop brings the scene back as it was before the run, node ids included: what the scripts and the clicks changed is gone. A canvas that comes
        from a `source` file is read from that file again, so an unsaved edit of its elements is lost. It ends the turn's edit step.
        Refused when the game already runs (it is the person's) and outside the editor; a click that cannot be made (not_found, not_clickable) ends
        the run with that error.
        """
        return agentchat_scripts.script_run(lambda method, params: current_link().call(method, params), frames, clicks, watch)

    return {"script_guide": script_guide, "script_run": script_run}


def make_context_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The five context tools. The three control methods are called as they are; the files tools and their refusals are agentchat_files.py's."""

    call = link_call(current_link)

    @reports_refusals
    def editor_selection() -> dict[str, Any]:
        """What the person has selected in the Scene Editor: {scene, count, truncated, primary, nodes: [{id, path, name, components}], uiElement}.

        `path` is an address the scene tools take; `primary` is the node the person means by "this"; `uiElement` is the element selected in UI elements. count 0 is no selection.
        """
        return call("editor_selection", {})

    @reports_refusals
    def editor_context() -> dict[str, Any]:
        """What the Todo tab would attach to a new entry: {node?, asset?, scene?, game?, branch?, commit?, screenshot?, log?}.

        Save the answer as it is to a file for `todo.py add --context-file`.
        """
        return call("editor_context", {})

    @reports_refusals
    def viewport_screenshot(max_size: int = 1024) -> Image:
        """A picture of the Viewport: what the game draws in the scene being edited, without the editor's gizmos, outlines or panels.

        max_size: the longer side is shrunk to at most this many pixels (16 to 4096). Refused with viewport_not_shown when the Viewport is closed or off the screen.
        """
        answer = call("viewport_screenshot", {"maxSize": max_size})
        try:
            return Image(data=base64.b64decode(answer["png_base64"], validate=True), format="png")
        except (KeyError, TypeError, ValueError, binascii.Error) as error:
            raise ToolError("the editor's picture of the Viewport could not be read") from error

    @reports_refusals
    def view_variant(seed: int, max_size: int = agentchat_files.DEFAULT_VIEW_SIZE) -> list[str | Image]:
        """Shows the picture of the variant `seed` of the art run in work or the last one (see generate_status), to judge it before accept_image.

        max_size: the longer side is shrunk to at most this many pixels (64 to 1024, default 512). Answers {seed, width, height, shownWidth, shownHeight} and the image.
        """
        png, description = agentchat_files.view_variant(call, seed, max_size)
        return [json.dumps(description), Image(data=png, format="png")]

    @reports_refusals
    def game_docs(path: str = "") -> dict[str, Any]:
        """The game's markdown docs, read only: with no path the names of the docs, with a path that doc.

        path: relative, `/`-separated: README.md, CLAUDE.md, docs/<...>.md or <folder>/CLAUDE.md, also under engine/. Nothing else is served (no source, config, hidden file or link).
        A doc over 64 KiB is cut (`truncated`).
        """
        return agentchat_files.game_docs(call, path)

    return {
        "editor_selection": editor_selection,
        "editor_context": editor_context,
        "viewport_screenshot": viewport_screenshot,
        "view_variant": view_variant,
        "game_docs": game_docs,
    }


def make_guide_tool(profile: str) -> Callable[..., str]:
    """The `guide` tool over the topics of one profile of bagi_guide.py."""

    @reports_refusals
    def guide(topic: str = "start") -> str:
        """How to use these tools; read it first. No topic: what the engine is, the workflow and the list of topics.

        topic: "content", "bindings" and the others the start topic lists.
        """
        return bagi_guide.read(topic, profile)

    return guide


def build_server(profile: Profile, current_link: Callable[[], EditorLink]) -> MCPServer:
    """The server of a profile. `current_link` answers, on the thread that runs a tool, the link of that call."""
    if not isinstance(bagi_mcp.session, SessionRouter):
        bagi_mcp.session = SessionRouter(bagi_mcp.session)
    server = MCPServer(SERVER_NAME, instructions=profile.instructions, subscriptions=False if profile.remote else None)
    own_tools = {**make_artgen_tools(current_link), **make_script_tools(current_link), **make_context_tools(current_link)}
    guide = make_guide_tool(profile.guide)
    for name in profile.tools:
        if name in GUIDE_TOOLS:
            server.add_tool(guide, name=name)  # not `served`: it reads no editor
            continue
        tool = getattr(bagi_mcp, name) if name in CONTENT_TOOLS else own_tools[name]
        server.add_tool(served(current_link, tool, name), name=name)
    return server


def make_server(host: str, port: int, label: str = DEFAULT_LABEL) -> tuple[MCPServer, EditorLink]:
    """The stdio server and its one link. `label` names the turn's edit group."""
    link = EditorLink(host, port, label)
    return build_server(STDIO, lambda: link), link


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="The agent's tool server over the editor's control API")
    parser.add_argument("--host", default=DEFAULT_HOST)
    parser.add_argument("--port", type=int, default=DEFAULT_PORT)
    parser.add_argument("--group-label", default=DEFAULT_LABEL, help="the label of the turn's edit group (1 to 128 bytes, no control character)")
    arguments = parser.parse_args(argv)
    server, link = make_server(arguments.host, arguments.port, arguments.group_label)
    try:
        server.run()
    finally:
        with link.lock:  # a tool still running holds it: the commit comes after its writes
            link.group.finish()
        link.session.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
