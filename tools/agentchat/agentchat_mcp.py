#!/usr/bin/env python3
"""The agent's tool server: an MCP server over the editor's control API (tools/agentchat/CLAUDE.md, "The agent's tools"). Run as a program it is the
stdio server that the model's program starts; a network gateway builds the remote profile of it with `build_server`.

    python3 tools/agentchat/agentchat_mcp.py --host 127.0.0.1 --port 8765 --group-label "agent: add a node"

It serves exactly the tools a profile names in agentchat_tools.py. The profile of the editor's own server and the code that builds a server are
tools/control/bagi_native_mcp.py's; this module adds the turn's edit group and the tools only the sidecar serves (the art and file tools, `script_run`).

The stdio server lives for one turn (the model's program starts it per message), so it owns the turn's edit group (agentchat_group.py): it opens the
group before the first scene write, commits it before `undo`, `redo`, `scene_save`, `doc_save` and `script_run` (the tools of GROUP_ENDING_TOOLS) and when
its input closes, so a turn that was cut short keeps its edits as one step. The model has no group tools. A connection that ends inside its group
without the commit (a killed server) is rolled back by the editor.
"""

import argparse
import json
import sys
from functools import partial
from pathlib import Path
from typing import Any, Callable

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

import agentchat_artgen  # noqa: E402
import agentchat_files  # noqa: E402
import agentchat_scripts  # noqa: E402
import bagi_guide  # noqa: E402
import bagi_native_mcp  # noqa: E402
from agentchat_group import DEFAULT_LABEL, TurnGroup  # noqa: E402
from agentchat_tools import ARTGEN_TOOLS, CONTENT_TOOLS, CONTEXT_TOOLS, GUIDE_TOOLS, REMOTE_TOOLS, SCRIPT_TOOLS  # noqa: E402
from bagi_control_client import DEFAULT_HOST, DEFAULT_PORT, BagiControlClient  # noqa: E402
from bagi_native_mcp import NOT_REACHABLE, Profile, link_call  # noqa: E402
from mcp.server.mcpserver import Image, MCPServer  # noqa: E402
from mcp.server.mcpserver.exceptions import ToolError  # noqa: E402,F401

INSTRUCTIONS = """\
Edits the content of a running BagiEngine editor (the scene, node files, screens, configs, the sprite library) through its control API.
Call guide() first. Read (scene_snapshot, doc_open, doc_snapshot), then the edits, then content_validate. The edits of a turn are one step of the editor's history: the server opens it at your first edit and commits it when the turn ends or before undo, redo and the saves.
Scripts: script_guide (the API, read it first), script_list, script_read, script_write (a Luau file under assets/, on disk at once and outside that step), script_reload, script_log, script_run (plays the scene for a moment, stops it, answers errors and log).
Images come from the editor's art session: generate_image starts a run of a free preset, generate_status shows it, accept_image takes a variant into the sprite library.
Context: editor_selection (what is selected), viewport_screenshot (the Viewport's picture), view_variant (a picture of a variant of the run), game_docs (the game's markdown docs, read only).
"""

REMOTE_INSTRUCTIONS = """\
Edits the content of your running BagiEngine editor (the scene, node files, screens, configs, the sprite library) through its control API.
Call guide() first. Read (scene_snapshot, doc_open, doc_snapshot), then the edits, then content_validate. Each write is its own step of the editor's history and undo takes one back; save (scene_save, doc_save) only when asked.
Context: editor_selection (what is selected), viewport_screenshot (the Viewport's picture).
Not served: image generation, the game's files, scripts, edit groups, running the game.
"""

# No host, port or reason: they are the gateway's own, and the person at the other end can act on none of them
REMOTE_NOT_REACHABLE = (
    "the editor is not reachable: open the project's page and keep it visible (a hidden tab runs no frame), or start the editor with --control, "
    "then try again (a write that was under way may have been applied, so read before repeating it)"
)


STDIO = Profile(CONTENT_TOOLS + ARTGEN_TOOLS + SCRIPT_TOOLS + CONTEXT_TOOLS + GUIDE_TOOLS, INSTRUCTIONS, NOT_REACHABLE, bagi_guide.APP)
REMOTE = Profile(REMOTE_TOOLS, REMOTE_INSTRUCTIONS, REMOTE_NOT_REACHABLE, bagi_guide.EDITOR, remote=True)
# What the editor's own server is generated from is APP of bagi_native_mcp.py; no Python program serves it

# The refusals of the art and file tools, besides the ones every tool reports
reports_refusals = partial(bagi_native_mcp.reports_refusals, also=(agentchat_artgen.ToolRefused,))


class EditorLink(bagi_native_mcp.EditorLink):
    """The native link with the turn's edit group (agentchat_group.py): opened before the first scene write, committed before the tools that end
    one. A `remote` profile has none."""

    def __init__(
        self, host: str, port: int, label: str = DEFAULT_LABEL, profile: Profile = STDIO, client_factory: Callable[..., BagiControlClient] = BagiControlClient
    ) -> None:
        super().__init__(host, port, profile, client_factory)
        self.group = None if profile.remote else TurnGroup(self.session.call, label)

    def before_scene_write(self) -> None:
        if self.group is not None:
            self.group.before_write()

    def before_group_ending(self) -> None:
        if self.group is not None:
            self.group.before_ending()

    def after_connect(self) -> None:
        if self.group is not None:
            self.group.forget()  # the editor rolled back the group of a connection that was lost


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
    """The script tools: `script_guide` of the native server and `script_run`, whose logic is agentchat_scripts.py's."""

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

    return {**bagi_native_mcp.make_script_tools(current_link), "script_run": script_run}


def make_context_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The four context tools: the native two, and the file tools, whose refusals are agentchat_files.py's."""

    call = link_call(current_link)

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

    return {**bagi_native_mcp.make_context_tools(current_link), "view_variant": view_variant, "game_docs": game_docs}


def build_server(profile: Profile, current_link: Callable[[], EditorLink]) -> MCPServer:
    """The server of a profile. `current_link` answers, on the thread that runs a tool, the link of that call."""
    extra = {**make_artgen_tools(current_link), **make_script_tools(current_link), **make_context_tools(current_link)}
    return bagi_native_mcp.build_server(profile, current_link, extra)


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
