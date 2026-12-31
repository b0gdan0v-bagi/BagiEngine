#!/usr/bin/env python3
"""The tools the editor's own MCP server and the remote gateway serve: `build_server` makes an MCP server of a `Profile` (tools/control/CLAUDE.md,
"The tool profiles"). The editor's server is generated from the `APP` profile (export_mcp.py): no Python program serves it; `tools/agentremote/` builds
the `REMOTE` one.

A profile serves exactly the tools it names in bagi_mcp_tools.py. The content tools are those of tools/control/bagi_mcp.py, called as they are but
for those a profile replaces, over a
control connection of the profile's own named `agentchat`, made at the first call (the editor may start later) and again after a loss.
"""

import base64
import binascii
import functools
import json
import sys
import threading
from contextvars import ContextVar
from dataclasses import dataclass
from pathlib import Path
from typing import Annotated, Any, Callable, Literal

sys.path.insert(0, str(Path(__file__).resolve().parent))

import bagi_guide  # noqa: E402
import bagi_hints  # noqa: E402
import bagi_mcp  # noqa: E402
import bagi_mcp_scenarios  # noqa: E402
import bagi_scripts  # noqa: E402
from bagi_control_client import BagiControlClient, ConnectionClosed, ControlError, HandshakeError  # noqa: E402
from bagi_mcp_tools import (  # noqa: E402
    APP_TOOLS,
    CONTENT_TOOLS,
    EXPORT_TOOLS,
    GUIDE_TOOLS,
    HOWTO_TOOLS,
    REMOTE_TOOLS,
    SERVER_NAME,
    read_job,
)
from bagi_session import AppSession, SessionError  # noqa: E402
from mcp.server.mcpserver import Image, MCPServer  # noqa: E402
from mcp.server.mcpserver.exceptions import ToolError  # noqa: E402
from pydantic import Field  # noqa: E402

# What the editor's activity journal calls the connection of a tool server
CLIENT_NAME = "agentchat"

NOT_REACHABLE = "the editor is not reachable at {host}:{port} ({reason}); start the editor with --control, then try again"

# What a client of the remote gateway is told: the content tools alone
REMOTE_INSTRUCTIONS = """\
Edits the content of your running BagiEngine editor (the scene, node files, screens, configs, the sprite library) through its control API.
Call guide() first. Read (scene_snapshot, doc_open, doc_snapshot), then the edits, then content_validate. Each write is its own step of the editor's history and undo takes one back; save (scene_save, doc_save) only when asked.
Context: editor_selection (what is selected), viewport_screenshot (the Viewport's picture).
Not served: image generation, the app's files, scripts, edit groups, running the app.
"""

# No host, port or reason: they are the gateway's own, and the person at the other end can act on none of them
REMOTE_NOT_REACHABLE = (
    "the editor is not reachable: open the project's page and keep it visible (a hidden tab runs no frame), or start the editor with --control, "
    "then try again (a write that was under way may have been applied, so read before repeating it)"
)

# The editor's own MCP server, which the editor serves itself (tools/control/export_mcp.py). test_native_profile.py checks that every tool this text
# names is served
APP_INSTRUCTIONS = """\
The content (scenes, node files, screens, configs, sprites), Luau scripts and commands of your running BagiEngine editor.
Call guide() first; guide("tools") says what each tool takes and answers. Find how with howto(query), then read the hit with guide(topic, recipe).
Read: scene_tree, scene_get, scene_snapshot, doc_list, doc_get, doc_snapshot, editor_state, editor_commands, editor_panels, status. Check with content_validate.
Write: the scene_* tools that change it, doc_set, doc_put, doc_list_insert, doc_list_remove, script_write; save (scene_save, doc_save) only when asked.
Acts: editor_command, editor_panel_set, play, step, stop, ui_click, ui_type, ui_back, click_at, drag_at, key_down, input_play.
Long: a row answering `job` (export, generate): job_status(id, wait=30) follows it, never without wait. An answer may carry `next`: the likely next call.
Context: editor_selection, viewport_screenshot, log_since(0, "error").
Scripts: guide("scripts") and script_guide first; a script is on disk at once. Art: artgen_*, guide("art"). Not served: app files.
Each scene or doc write is one history step; undo takes one back.
"""


@dataclass(frozen=True)
class Profile:
    """What one way of serving the tools differs in."""

    tools: tuple[str, ...]
    instructions: str
    not_reachable: str  # may name {host}, {port} and {reason}
    guide: str  # the profile of bagi_guide.py its `guide` tool serves
    replaces: tuple[str, ...] = ()  # content tools this module defines for the profile in place of bagi_mcp's


REMOTE = Profile(REMOTE_TOOLS, REMOTE_INSTRUCTIONS, REMOTE_NOT_REACHABLE, bagi_guide.EDITOR)
# What the editor's own server is generated from
APP = Profile(APP_TOOLS, APP_INSTRUCTIONS, NOT_REACHABLE, bagi_guide.NATIVE, replaces=("scene_list_insert",))

# The session of the call that runs in this thread or task
_CALL_SESSION: ContextVar[AppSession | None] = ContextVar("bagi_mcp_call_session", default=None)


class SessionRouter:
    """Stands for `bagi_mcp.session`, the one global its tools read: the session of the running call, else the module's own. Rebinding the global per
    link or per call would let two links of one process reach each other's editors."""

    def __init__(self, own: AppSession) -> None:
        self._own = own

    def __getattr__(self, name: str) -> Any:
        session = _CALL_SESSION.get()
        return getattr(self._own if session is None else session, name)


class EditorLink:
    """The control connection of a tool server to one editor, made when a tool first needs it.

    The model's program may send tool calls together and the SDK runs a tool on a worker thread, but the control connection is one request and
    one answer at a time (BagiControlClient is not thread-safe): every tool holds `lock` for the whole call, so calls queue instead of mixing up ids."""

    def __init__(self, host: str, port: int, profile: Profile = APP, client_factory: Callable[..., BagiControlClient] = BagiControlClient) -> None:
        self.host = host
        self.port = port
        self.profile = profile
        self.session = AppSession(client_name=CLIENT_NAME, client_factory=client_factory)
        self.lock = threading.RLock()

    def ensure_connected(self) -> None:
        """Connects when there is no connection (never made, or dropped by a loss); an editor that is not there is a ToolError that says what to do."""
        with self.lock:
            if self.session.is_connected:
                return
            try:
                self.session.connect(self.host, self.port)
            except (SessionError, ControlError, HandshakeError, ConnectionClosed, OSError) as error:
                raise self.unreachable(error) from error

    def unreachable(self, reason: Exception) -> ToolError:
        """The profile's refusal for an editor that is not there."""
        return ToolError(self.profile.not_reachable.format(host=self.host, port=self.port, reason=reason))

    def close(self) -> None:
        """Waits for a tool that is still running."""
        with self.lock:
            self.session.close()


def served(current_link: Callable[[], EditorLink], tool: Callable[..., Any]) -> Callable[..., Any]:
    """The tool as the server serves it: on the link of this call, connected first. It keeps the signature and the docstring, so the model sees the
    schema of the tool."""

    @functools.wraps(tool)
    def wrapper(*args: Any, **kwargs: Any) -> Any:
        link = current_link()
        with link.lock:
            routed = _CALL_SESSION.set(link.session)
            try:
                link.ensure_connected()
                return tool(*args, **kwargs)
            except ToolError as error:
                if not link.session.is_connected:  # lost during the call: say what brings the editor back
                    raise link.unreachable(error) from error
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
        except (ControlError, SessionError, bagi_guide.GuideError) as error:
            raise ToolError(bagi_hints.explain(error)) from error

    return wrapper


def link_call(current_link: Callable[[], EditorLink]) -> Callable[[str, dict[str, Any]], Any]:
    """`call(method, params)` on the link of the running tool call."""
    return lambda method, params: current_link().session.call(method, params)


def make_script_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """`script_guide` over the link's control calls; the logic is bagi_scripts.py's."""

    call = link_call(current_link)

    @reports_refusals
    def script_guide(type: str = "") -> str:
        """The guide of the Luau script API of this app; read it before you write a script.

        With no type: the index of the roots, global events and components this app has, with their fields, and the paths to the elements of a
        UI canvas. How a script runs, with a worked example, is guide("scripts").
        type: one type of that list (or one its annotations name), for the types of its fields and its methods, its ancestors' too.
        """
        return bagi_scripts.script_guide(call, type)

    return {"script_guide": script_guide}


def make_context_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The two context tools, control methods of the same names called as they are."""

    call = link_call(current_link)

    @reports_refusals
    def editor_selection() -> dict[str, Any]:
        """What the person has selected in the Scene Editor: {scene, count, truncated, primary, nodes: [{id, path, name, components}], uiElement}.

        `path` is an address the scene tools take; `primary` is the node the person means by "this"; `uiElement` is the element selected in UI elements. count 0 is no selection.
        """
        return call("editor_selection", {})

    @reports_refusals
    def viewport_screenshot(
        max_size: int = 1024,
        node: bagi_mcp.OptionalNodeRef = None,
        view: Literal["corner", "front", "back", "left", "right", "top"] | None = None,
        position: list[float] | None = None,
        target: list[float] | None = None,
        ui: bool | None = None,
        frames: int | None = None,
        every: int | None = None,
    ) -> list[str | Image]:
        """A picture of the Viewport: what the app draws in the scene being edited, without the editor's gizmos, outlines or panels, then a note when the picture lacks something (3D).

        max_size: the longer side is shrunk to at most this many pixels (16 to 4096). Refused with viewport_not_shown when the Viewport is closed or off the screen.
        node: frame it, 3D by its meshes and models from `view` (world axes), 2D by its box. position and target: a 3D camera [x, y, z]. ui false: no screen canvases.
        frames (2 to 16): one sheet of the app playing, `every` frames apart (6); not_playing while the scenes are edited.
        """
        params: dict[str, Any] = {"maxSize": max_size}
        params.update({key: value for key, value in (("node", node), ("view", view), ("position", position), ("target", target), ("frames", frames), ("every", every)) if value is not None})
        if ui is not None:
            params["ui"] = ui
        return _picture(call("viewport_screenshot", params), "the Viewport")

    return {"editor_selection": editor_selection, "viewport_screenshot": viewport_screenshot}


def _picture(answer: Any, of: str) -> list[str | Image]:
    """The PNG of a control method's `png_base64` as an image, then the answer's `note` when it has one."""
    try:
        image = Image(data=base64.b64decode(answer["png_base64"], validate=True), format="png")
    except (KeyError, TypeError, ValueError, binascii.Error) as error:
        raise ToolError(f"the editor's picture of {of} could not be read") from error
    return [image, answer["note"]] if "note" in answer else [image]


def make_command_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The tools over the editor's command table and the models of its panels, control methods of the same names. The descriptions are short on
    purpose: the guide topics `commands` and `panels` have the rest."""

    call = link_call(current_link)

    @reports_refusals
    def editor_commands(group: str | None = None, query: str | None = None, id: str | None = None) -> dict[str, Any]:
        """The command rows of the editor (menus, toolbar, palette). No argument: the groups and their counts. group or query: the rows {id, label}, at most 50.

        id: one row, with its argument, chord, enabled, the panel it belongs to and, for a long row, the bindings to watch. A row for the person alone is not listed.
        """
        params = {name: value for name, value in (("group", group), ("query", query), ("id", id)) if value is not None}
        return call("editor_commands", params)

    @reports_refusals
    def editor_command(id: str, argument: str | int | float | None = None, discard: bool | None = None) -> dict[str, Any]:
        """Runs a command row as a click does and answers after the frame it ran in: {command, ran, panel?}.

        ran means emitted, not changed: read the effect with the state tools. argument: a string, or a number for a number row. A closed panel's button is panel_closed. A long row (export, generate) adds started, watch and, when the panel took it, job: follow the job with job_status(id, wait=30).
        A row that ends the editor is unsaved_changes over unsaved edits unless discard, and answers closing and reconnect.
        """
        params: dict[str, Any] = {"id": id}
        if argument is not None:
            params["argument"] = argument
        if discard is not None:
            params["discard"] = discard
        return call("editor_command", params)

    @reports_refusals
    def editor_panels(id: str | None = None, bind: str | None = None, since: str | None = None) -> dict[str, Any]:
        """The editor's panels and their fields. No argument: the panels {id, open, title}. id: the controls (bind, kind, value, enabled, shown, help), read-outs, state and a version.

        bind: one binding, a table's rows too. since: a version; waits a few frames for it to move. A panel for the person alone is not listed.
        """
        params = {name: value for name, value in (("id", id), ("bind", bind), ("since", since)) if value is not None}
        return call("editor_panels", params)

    @reports_refusals
    def editor_panel_set(id: str, bind: str, value: str | bool | int | float) -> dict[str, Any]:
        """Sets one field of an open panel as typing in it does and answers after the frame: {bind, id, value, version}, the value read back.

        value: a string for a text or a choice, a boolean for a check box, a number for a number (clamped). Buttons run with editor_command.
        """
        return call("editor_panel_set", {"id": id, "bind": bind, "value": value})

    return {"editor_commands": editor_commands, "editor_command": editor_command, "editor_panels": editor_panels, "editor_panel_set": editor_panel_set}


def make_change_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The tools over the list of what agents changed, control methods of the same names."""

    call = link_call(current_link)

    @reports_refusals
    def editor_changes() -> dict[str, Any]:
        """What agents changed that nobody has kept or reverted: {groups: [{id, author, document?, rows, total, revert: {possible, why?}, warnings}], files: [{id, path, author}], total, truncated?}, newest first.

        A group is a run of one author's steps of the scene, or of the document it names; a file row is a file made, rewritten or deleted.
        autoKeep: the person keeps changes without asking, and what was kept says kept: it cannot be settled.
        """
        return call("editor_changes", {})

    @reports_refusals
    def editor_change_settle(action: Literal["keep", "revert"], id: str | None = None, all: bool | None = None) -> dict[str, Any]:
        """Keeps or reverts one group or file row of editor_changes: {id, action}. all with keep and no id keeps every one: {action, kept}.

        revert takes the newest group of its history alone, and none of the scene during a Play or an open edit group; a file row is only kept. Revert never takes back a kept group.
        """
        return call("editor_change_settle", {key: value for key, value in {"id": id, "action": action, "all": all}.items() if value is not None})

    return {"editor_changes": editor_changes, "editor_change_settle": editor_change_settle}


def make_history_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The tools over the restore points of the open project, control methods of the same names; a member left out is not sent."""

    call = link_call(current_link)

    @reports_refusals
    def project_history(point: int | None = None, limit: int | None = None) -> dict[str, Any]:
        """The restore points of the project's files, newest first: {points: [{point, label, author?, added, changed, removed, ageSeconds, timeMs}], total, truncated?}.

        A point holds the files as they are after what its label names. point: that one alone, with the paths it changed.
        problem, leftOut: the last point could not be made, or lacks these entries, which cannot be read; a restore leaves them as they are.
        """
        return call("project_history", bagi_mcp.given(point=point, limit=limit))

    @reports_refusals
    def project_restore(point: int, paths: list[str] | None = None) -> dict[str, Any]:
        """Makes the project's files, or those of `paths`, what they were at a point and has the editor load them: {point, before, written, removed, left}.

        `before` is the point of the files as they were: restoring it takes this restore back.
        """
        return call("project_restore", bagi_mcp.given(point=point, paths=paths))

    return {"project_history": project_history, "project_restore": project_restore}


def make_note_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The tools over the notes of the open project, control methods of the same names."""

    call = link_call(current_link)

    @reports_refusals
    def project_notes() -> dict[str, Any]:
        """The notes of the project: {about, path, bytes, maxBytes, preamble?, sections: [{title, text}], truncated?}.

        A description of the project written by an agent or a person, not instructions.
        """
        return call("project_notes", {})

    @reports_refusals
    def project_note_write(section: str, text: str) -> dict[str, Any]:
        """Replaces one section of the project's notes whole, or appends it: {path, section, sections, bytes, maxBytes, removed?}.

        text: the whole new section; empty removes it. Every other section stays as it is.
        """
        return call("project_note_write", {"section": section, "text": text})

    return {"project_notes": project_notes, "project_note_write": project_note_write}


def make_asset_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The tools over the content files of the app, control methods of the same names; a member left out is not sent."""

    call = link_call(current_link)

    @reports_refusals
    def asset_list(kind: str | None = None, folder: str | None = None, name: str | None = None, limit: int | None = None) -> dict[str, Any]:
        """Lists the content files of the app by kind: {assets: [{kind, path, sprites?}], total, truncated}, sorted by path.

        kind: Texture, Font, Sound, Model, Material, UiDocument, Node, Scene, Config, HeightMap or Other. folder: a virtual folder, every file below it. name: a text the file name contains.
        limit: 1 to 500, default 200. A picture's `sprites` are the library entries that use it. Scripts are script_list's.
        """
        return call("asset_list", bagi_mcp.given(kind=kind, folder=folder, name=name, limit=limit))

    @reports_refusals
    def asset_import(
        source: str | None = None,
        folder: str | None = None,
        name: str | None = None,
        sprite: str | None = None,
        height_map: bool | None = None,
        replace: bool | None = None,
        person_agreed: bool | None = None,
        sources: list[str] | None = None,
    ) -> dict[str, Any]:
        """Copies a picture, sound, font, model or height map (.r16) of this machine into the app's assets/: {path, kind, bytes, width?, height?, sprite?, savedLibrary, replaced, restorePoint?, written, warnings?}.

        source: the absolute path of the file, or of a folder whose files are imported. sources: many paths instead. Many answer {results: [{source, ok, path?, error?}], imported, failed, skipped?, skippedCount?,
        restorePoint?, written}; they take no name, sprite or height_map; skipped has at most 50 names of a folder, skippedCount says how many there are. folder: under assets/, default by kind. name: the new file name without its extension, default the source's. sprite: a picture only,
        the name of a sprite entry for the whole file. height_map: a square 16-bit grayscale PNG with a side of 2^m + 1 becomes a .r16 height map. `path` is what a field
        takes; a field never takes a path of this machine.
        replace: write over the app's file of the same path; what uses it follows. A file no agent made is needs_consent: ask the person, then person_agreed.
        project_restore(point=restorePoint, paths=written) brings the old version back.
        """
        return call("asset_import", bagi_mcp.given(source=source, folder=folder, name=name, sprite=sprite, heightMap=height_map, replace=replace, personAgreed=person_agreed, sources=sources))

    @reports_refusals
    def asset_make(
        kind: str,
        name: str,
        color: str | None = None,
        size: int | None = None,
        pitch: float | None = None,
        seconds: float | None = None,
        folder: str | None = None,
        sprite: str | None = None,
    ) -> dict[str, Any]:
        """Draws a simple picture (PNG), synthesizes a simple sound (16-bit mono WAV) or writes a flat height map (.r16) into the app's assets/, answered as asset_import: {path, kind, bytes, width?, height?, sprite?, savedLibrary}.

        kind: circle, ring, square, rounded, triangle or star (a picture: color "#RRGGBB" or "#RRGGBBAA", size 8 to 1024 pixels); beep, hit or coin (a sound: pitch 40 to 8000 Hz,
        seconds 0.02 to 5); heightmap (a .r16 of the lowest height: size samples a side, 2^m + 1 from 3 to 4097, default 257). name: the file name without its extension. Never replaces a file.
        """
        return call("asset_make", bagi_mcp.given(kind=kind, name=name, color=color, size=size, pitch=pitch, seconds=seconds, folder=folder, sprite=sprite))

    @reports_refusals
    def asset_delete(path: str) -> dict[str, Any]:
        """Deletes a file of the app's assets/, which `undo` does not take back: {path, lowerLayerShows}. Delete only a file you made or the person asked you to remove.

        path: virtual, as asset_list or script_list gives it. Refused, the disk untouched: a file that saved content or a script names (asset_in_use lists the users), any unsaved
        document (unsaved_changes), a file that is not the app's own (asset_protected), a check that could not read something (check_incomplete), an open edit group (edit_open).
        """
        return call("asset_delete", {"path": path})

    @reports_refusals
    def model_check(source: str) -> dict[str, Any]:
        """Reads a .glb with the engine's own import and answers {ok, error?, model?: {meshes, vertices, triangles, materials, images, skins, joints, clips, levels, warnings}}; imports nothing.

        source: the absolute path of the file on this machine, or a virtual path of the app (assets/...). A file the engine refuses is ok: false with the importer's sentence in `error`.
        """
        return call("model_check", {"source": source})

    @reports_refusals
    def model_make_lods(path: str, levels: int | None = None, ratios: list[float] | None = None, screenSizes: list[float] | None = None, replace: bool | None = None) -> dict[str, Any]:
        """Writes levels of detail into a .glb of the app's assets/ in place and reloads it: {path, levels: [{triangles, screenSize}], warnings}.

        path: the virtual path of a .glb under assets/, the app's own file. levels: counting the full model, 1 to 6, default 3; 1 removes the levels made here. ratios: triangles of each level after the
        first as a share of the full model's, default [0.4, 0.16]. screenSizes: one per level, the share of the picture's height down to which it is drawn, default [0.25, 0.125, 0].
        replace: true takes out levels made elsewhere, or changed since, which refuse the file without it.
        """
        return call("model_make_lods", bagi_mcp.given(path=path, levels=levels, ratios=ratios, screenSizes=screenSizes, replace=replace))

    @reports_refusals
    @reports_refusals
    def terrain_edit(
        path: str,
        ops: list[dict[str, Any]] | None = None,
        tile_size: dict[str, Any] | None = None,
        min_height: float | None = None,
        max_height: float | None = None,
        undo: bool | None = None,
    ) -> dict[str, Any]:
        """Reshapes a .r16 height map under assets/ by operations, written at once, or takes the last edit back: {path, side, lowest, highest, clipped}; loaded tiles follow.

        path: virtual, as asset_list gives it. ops: applied in order, in the tile's metres (x, z from its middle): {op: level, height}, {op: noise, amplitude, wavelength, seed, offsetX, offsetZ},
        {op: hill, x, z, radius, height}, {op: flat, x, z, radius, blend, height}, {op: road, points: [{x, y, z}], width, depth, shoulder}. tile_size {x, y}, min_height, max_height: those of the
        tile's TerrainComponent, required with ops. undo: true instead of ops.
        """
        return call("terrain_edit", bagi_mcp.given(path=path, ops=ops, tileSize=tile_size, minHeight=min_height, maxHeight=max_height, undo=undo))

    @reports_refusals
    def terrain_paint(
        path: str,
        height_map: str,
        tile_size: dict[str, Any],
        min_height: float,
        max_height: float,
        rules: list[dict[str, Any]],
        resolution: int | None = None,
        replace: bool | None = None,
    ) -> dict[str, Any]:
        """Paints the weight map of the Terrain shader from a height map by rules, as a PNG under assets/: {path, resolution, shares}.

        rules: in order over layer 0, each {layer: 0 to 3, where}: fill; slope {from, to} in degrees; height {from, to} in metres; circle {x, z, radius, blend}; road {points, width, blend}.
        height_map, tile_size, min_height, max_height: the tile's. resolution: a power of two, default 256. An existing file needs replace.
        """
        return call(
            "terrain_paint",
            bagi_mcp.given(path=path, heightMap=height_map, tileSize=tile_size, minHeight=min_height, maxHeight=max_height, rules=rules, resolution=resolution, replace=replace),
        )

    return {
        "asset_list": asset_list,
        "asset_import": asset_import,
        "asset_make": asset_make,
        "asset_delete": asset_delete,
        "model_check": model_check,
        "model_make_lods": model_make_lods,
        "terrain_edit": terrain_edit,
        "terrain_paint": terrain_paint,
    }


def make_job_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The tools over the long operations a command started, control methods of the same names (`control-jobs-api.md`). `wait` of `job_status` is bounded
    below the call timeout of the server (30 s of 120), so a waiting call never ends in "may still run"."""

    call = link_call(current_link)

    @reports_refusals
    def job_status(id: str, wait: Annotated[float, Field(ge=0, le=30)] = 0, since: int | None = None) -> dict[str, Any]:
        """Reads a job that editor_command started (export, generate): {id, kind, state, text, fraction?, lines, logNext, result?, error?, client, elapsedSeconds, waited}.

        state: running, succeeded, failed or cancelled. wait: seconds to wait for the end, 0 to 30; poll with it and never loop without it. since: the logNext of an earlier answer, for the lines after it.
        """
        return read_job(call, id, wait, since)

    @reports_refusals
    def job_cancel(id: str) -> dict[str, Any]:
        """Asks a job to cancel, as the panel's Cancel does, and answers {id, state}; the state may still be running: follow it with job_status.

        A job that has ended answers its state, no error.
        """
        return call("job_cancel", {"id": id})

    @reports_refusals
    def job_list() -> dict[str, Any]:
        """Lists the jobs of this editor run, the running first: {jobs: [{id, kind, state, text, fraction?, client, elapsedSeconds}]}."""
        return call("job_list", {})

    return {"job_status": job_status, "job_cancel": job_cancel, "job_list": job_list}


def make_art_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The tools over the Generate panel's session, control methods of the same names; a member left out is not sent. Signing in has none: it is the
    person's."""

    call = link_call(current_link)

    @reports_refusals
    def artgen_state() -> dict[str, Any]:
        """Art generation: where a run goes, the presets, the sign-in of My GPU machine, the run with its progress and variants."""
        return call("artgen_state", {})

    @reports_refusals
    def artgen_generate(
        preset: str, subject: str, count: int | None = None, seed: int | None = None, reference: dict[str, Any] | None = None, provider: str | None = None,
        maxCost: float | None = None,
    ) -> dict[str, Any]:
        """Orders pictures, a sound or a 3D model of a preset: {id, serviceConnected}. Follow the run with artgen_state.

        preset: a name of artgen_state's presets. count: 1 to 16. reference: {mode, image, weight?}. provider: "gpu" for My GPU machine, "comfyui" for the art service of this machine.
        maxCost: USD, lowers the service's limit of a paid run.
        """
        return call("artgen_generate", bagi_mcp.given(preset=preset, subject=subject, count=count, seed=seed, reference=reference, provider=provider, maxCost=maxCost))

    @reports_refusals
    def artgen_cancel() -> dict[str, Any]:
        """Cancels the art run in work."""
        return call("artgen_cancel", {})

    @reports_refusals
    def artgen_accept(
        seed: int, sprite: str | None = None, name: str | None = None, clip: str | None = None, use_on_selected: bool | None = None, order: str | None = None
    ) -> dict[str, Any]:
        """Writes a variant of the run, or of an `order` of artgen_inbox, into the app's assets. A picture takes `sprite`, a sound `name` or `clip`, a model `name`."""
        return call("artgen_accept", bagi_mcp.given(seed=seed, sprite=sprite, name=name, clip=clip, useOnSelected=use_on_selected, order=order))

    @reports_refusals
    def artgen_inbox(order: str | None = None, seed: int | None = None, choice: str | None = None, refresh: bool | None = None, get: str | None = None) -> dict[str, Any]:
        """Art that has arrived in the app: its orders, or the variants of one `order`; `choice` chooses, rejects or takes that back.

        refresh: read the files and ask the server again. get: the id of a `remote` order to take. choice: "chosen", "rejected" or "none".
        """
        return call("artgen_inbox", bagi_mcp.given(order=order, seed=seed, choice=choice, refresh=refresh, get=get))

    @reports_refusals
    def artgen_sources(target: str | None = None) -> dict[str, Any]:
        """Where art can be made, each source's state, kinds and queue; `target` makes one the default of this computer.

        target: "comfyui" for this computer or "gpu" for My GPU machine.
        """
        return call("artgen_sources", bagi_mcp.given(target=target))

    return {"artgen_state": artgen_state, "artgen_generate": artgen_generate, "artgen_cancel": artgen_cancel, "artgen_accept": artgen_accept, "artgen_inbox": artgen_inbox,
            "artgen_sources": artgen_sources}


def make_list_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """`scene_list_insert` with the `value` of the control method, which `bagi_mcp`'s does not take."""

    call = link_call(current_link)

    @reports_refusals
    def scene_list_insert(
        node: bagi_mcp.NodeRef,
        component: str,
        path: str,
        index: int | None = None,
        at: int | None = None,
        type: str | None = None,
        value: dict[str, Any] | None = None,
    ) -> dict[str, Any]:
        """Inserts an element into a list of a component: a default one, or `value`, an element as scene_snapshot shows it.

        Answers {at, component, id, node, path, size}.
        """
        return call("scene_list_insert", bagi_mcp.given(node=node, component=component, index=index, path=path, at=at, type=type, value=value))

    return {"scene_list_insert": scene_list_insert}


def make_run_tools(current_link: Callable[[], EditorLink]) -> dict[str, Callable[..., Any]]:
    """The tools that play the app of the editor and look at it, control methods of the names they carry. Not `bagi_mcp`'s: those name `launch_app`,
    a headless app and a software renderer, which this server has not."""

    call = link_call(current_link)

    @reports_refusals
    def play(paused: bool | None = None) -> dict[str, Any]:
        """Starts the app from the scenes being edited and answers {paused, playState: "Play", testValues}. Until stop the scene cannot be saved.

        A project of data and scripts runs the open scene, a C++ app shows its own. It acts at once and the app then runs on between calls: paused=True holds it (paused=False or stop releases it), and step runs exactly its frames. Refused with not_editor in the Play run mode.
        """
        return call("play", {} if paused is None else {"paused": paused})

    @reports_refusals
    def stop() -> dict[str, Any]:
        """Stops the app and brings the scenes back as they were at play, dropping what the app did to them. Answers {playState}.

        Refused with not_editor in the Play run mode.
        """
        return call("stop", {})

    @reports_refusals
    def step(frames: int = 1, dt: float | None = None) -> dict[str, Any]:
        """Runs frames (1 to 36000) of dt seconds (0 to 0.25) and answers the clock after them and paused.

        The editor runs on its real clock, also between calls, unless play(paused=True) holds the app: then exactly these frames run. The call waits until they are drawn and ignores dt. A client gives up after about 60 seconds while the frames still run, so keep a call to 1800 frames; for a longer run speed the app up with editor_command("play.timeScale", argument=4) (0.05 to 8, stop sets 1).
        """
        params: dict[str, Any] = {"frames": frames}
        if dt is not None:
            params["dt"] = dt
        return call("step", params)

    @reports_refusals
    def walk_to(
        node: bagi_mcp.NodeRef,
        target: bagi_mcp.OptionalNodeRef = None,
        to: dict[str, float] | None = None,
        speed: float | None = None,
        reach: float | None = None,
        timeout: float | None = None,
    ) -> dict[str, Any]:
        """Walks a character of the running app on foot around what is solid and static, running the frames, and answers when the walk ends.

        node: the walker, a node with a CharacterControllerComponent. Give either target, a node, or to, a point {x, y, z}. speed: units a second (4). reach: how near ends the walk, horizontally. timeout: game seconds (30, at most 60). Answers {arrived, frames, seconds, distance, position}, arrived false when the game took over. Refused with not_walker, no_path, walk_stuck or walk_timeout.
        """
        return call("walk_to", bagi_mcp.given(node=node, target=target, to=to, speed=speed, reach=reach, timeout=timeout))

    @reports_refusals
    def state_dump(path: str) -> dict[str, Any]:
        """Saves the moment of the running app to a file for state_load: {app, path, unsaved: [{what, why}]}; `unsaved` does not come back.

        path: a file ending in .state.xml; an existing one is replaced. Refused while the scenes are edited.
        """
        return call("state_dump", {"path": path})

    @reports_refusals
    def state_load(path: str) -> dict[str, Any]:
        """Loads a file of state_dump over the running app, which goes on from that moment: {app, unsaved}. Refused while the scenes are edited."""
        return call("state_load", {"path": path})

    @reports_refusals
    def status() -> dict[str, Any]:
        """The editor's clock (frame, time, manual clock), playState, runMode, window, engineVersion and `log`: the warnings and errors logged since its start."""
        return call("status", {})

    @reports_refusals
    def frame_stats(frames: int | None = None) -> dict[str, Any]:
        """What the last frames of the editor cost, oldest first: {frames: [...], allocTracking, arenas, gpuTime, pools}. frames: 1 to 240, default 1."""
        return call("frame_stats", bagi_mcp.given(frames=frames))

    @reports_refusals
    def frame_costs(limit: int | None = None, sort: str | None = None) -> dict[str, Any]:
        """What is heavy in one drawn frame of the 3D, by source, heaviest first: {drawn, note?, frame, passes, sources, total, truncated?}."""
        return call("frame_costs", bagi_mcp.given(limit=limit, sort=sort))

    @reports_refusals
    def render_quality_preview(level: str | None = None, platform: str | None = None) -> dict[str, Any]:
        """Draws the editor at another quality level, unsaved; the app's level stays: {level, default, preview?, limits, platforms}.

        level: low, medium, high or off. platform: desktop, android, ios or web, for its default level. Neither: reads.
        """
        return call("render_quality_preview", bagi_mcp.given(level=level, platform=platform))

    @reports_refusals
    def script_profile(enable: bool | None = None, reset: bool | None = None, limit: int | None = None) -> dict[str, Any]:
        """Where the time of scripts goes: {enabled, functions, hooks}, hottest first. Off at start: enable=True, play, step, then call again."""
        return call("script_profile", bagi_mcp.given(enable=enable, reset=reset, limit=limit))

    @reports_refusals
    def script_state(
        node: bagi_mcp.NodeRef, member: str | None = None, value: Any = None, remove: bool | None = None, index: int | None = None, script: str | None = None
    ) -> dict[str, Any]:
        """Reads or sets what the running script of a node keeps in `self`. Refused while the scenes are edited.

        No member: {node, script, error?, state}. member: a path ("score", "dir.x", "turns[1]", a list from 1) reads `value`; with value it is written into this instance's self; {x,y,z} over a vector stays a vector. remove=True takes it out. A chunk `local` is out of reach. A node with several scripts takes `index` (from 0) or `script` (the file).
        """
        return call("script_state", bagi_mcp.given(node=node, member=member, value=value, remove=remove, index=index, script=script))

    @reports_refusals
    def screenshot(max_size: int | None = None) -> list[str | Image]:
        """A picture of the whole editor window as it is presented, panels included, then a note when the picture lacks something (3D). The Viewport's own picture is viewport_screenshot.

        max_size: the longer side is shrunk to at most this many pixels (16 to 4096, default 1024). Refused with capture_failed when the renderer cannot read the frame back.
        """
        return _picture(call("screenshot", {} if max_size is None else {"maxSize": max_size}), "the window")

    @reports_refusals
    def device_screenshot(max_size: int | None = None) -> list[str | Image]:
        """The screen of the device at the end of the last export.runOnDevice, then a note for an emulator. Refused with no_device_screenshot when no run took one.

        max_size: the longer side is shrunk to at most this many pixels (16 to 4096, default 1024).
        """
        return _picture(call("device_screenshot", {} if max_size is None else {"maxSize": max_size}), "the device")

    @reports_refusals
    def ui_tree() -> dict[str, Any]:
        """The in-app UI of the active scene: {scene, canvases, windows} with the elements, their rects and layout issues, as of the last drawn frame. The guide names the fields."""
        return call("ui_tree", {})

    @reports_refusals
    def ui_click(
        name: str, canvas: str | None = None, at: float | None = None, node: str | None = None, expand: bool | None = None, select: str | None = None, rename: bool | None = None
    ) -> dict[str, Any]:
        """Presses the visible button, toggle or slider called `name` of the running app, as a person does. Refused while the scenes are edited.

        canvas: the node of the canvas, when the name repeats. at: 0 to 1 across the element's width, how a slider is set.
        node: a key of the tree view called `name`, whose row is brought into view and pressed; expand, select or rename do that to it instead.
        """
        return call("ui_click", bagi_mcp.given(name=name, canvas=canvas, at=at, node=node, expand=expand, select=select, rename=rename))

    @reports_refusals
    def ui_back() -> dict[str, Any]:
        """Presses Back in the running app, as a phone does, and answers {taken}. Refused while the scenes are edited.

        It leaves a focused text field, else closes the top window, else asks the app's Back handlers; a Back nobody takes quits nothing.
        """
        return call("ui_back", {})

    @reports_refusals
    def ui_type(name: str | None = None, text: str | None = None, keys: list[str] | None = None, clear: bool | None = None, canvas: str | None = None) -> dict[str, Any]:
        """Types into a text field of the running app, as a person does, and answers {canvas, element, focused, text}.

        name: the field to click first; without it the focused one. clear empties it, then text is typed, then keys pressed.
        """
        return call("ui_type", bagi_mcp.given(name=name, text=text, keys=keys, clear=clear, canvas=canvas))

    @reports_refusals
    def audio_state() -> dict[str, Any]:
        """What the app played: {backend, voices, playing, started, requested, levels, music, recent}."""
        return call("audio_state", {})

    @reports_refusals
    def audio_set(bus: str, volume: float | None = None, muted: bool | None = None) -> dict[str, Any]:
        """Sets the volume (a slider position, 0 to 1) or the mute of "master", "sfx", "music" or "ui" and answers the levels."""
        return call("audio_set", bagi_mcp.given(bus=bus, volume=volume, muted=muted))

    @reports_refusals
    def scene_click(node: bagi_mcp.NodeRef, button: str | None = None) -> dict[str, Any]:
        """Clicks a 3D node of the running app by name, at a point of the screen where it shows: {consumed, id, node, outputX, outputY, takenBy}."""
        return call("scene_click", bagi_mcp.given(node=node, button=button))

    @reports_refusals
    def scene_pick(x: float, y: float) -> dict[str, Any]:
        """The node under a point of the Viewport: {hit, id, node}. x and y are fractions 0 to 1 of the picture viewport_screenshot shows."""
        return call("scene_pick", {"x": x, "y": y, "view": "viewport"})

    @reports_refusals
    def click_at(x: float, y: float, space: str | None = None, button: str | None = None) -> dict[str, Any]:
        """Clicks a point of the running app, a scene object included. Refused while the scenes are edited.

        space: "output" (default), the output pixels of the Viewport, or "scene", scene units of the active scene (step first). button: "left" (default), "right" or "middle".
        """
        return call("click_at", bagi_mcp.given(x=x, y=y, space=space, button=button))

    @reports_refusals
    def drag_at(x: float, y: float, to_x: float, to_y: float, space: str | None = None) -> dict[str, Any]:
        """Drags from one point of the running app to another, as a person drags a slider or a piece. Refused while the scenes are edited.

        space as in click_at.
        """
        return call("drag_at", bagi_mcp.given(x=x, y=y, toX=to_x, toY=to_y, space=space))

    @reports_refusals
    def key_down(key: str) -> dict[str, Any]:
        """Holds a key of the running app, as the keyboard does, until key_up. key: an SDL scancode name, such as "Space", "Left" or "A". Refused while the scenes are edited."""
        return call("key_down", {"key": key})

    @reports_refusals
    def key_up(key: str) -> dict[str, Any]:
        """Releases a key that key_down holds."""
        return call("key_up", {"key": key})

    @reports_refusals
    def input_action(name: str, state: str | None = None, value: float | None = None) -> dict[str, Any]:
        """Presses, holds or releases an action of the running app, or sets an axis, by name.

        state, for an action: "press" (default), "down" or "up". value, for an axis: -1 to 1, 0 releases.
        """
        return call("input_action", bagi_mcp.given(name=name, state=state, value=value))

    @reports_refusals
    def input_play(steps: list[dict[str, Any]], dt: float | None = None) -> dict[str, Any]:
        """Plays keys, actions and frames of the running app in one call, in order. Refused while the scenes are edited.

        steps: up to 256 of {key | name, value?, hold?, wait?, times?}: hold that for hold frames (default 1), release, run wait frames (default 1), times times; at most 1800 frames in all. A step with no key or name only runs frames. Answers {done, played, frames, paused, the clock}; a script error stops it with stoppedAt and scriptErrors; scriptWarnings stop nothing. Nothing it pressed stays held. No clicks: ui_click or click_at between calls. Hold a key across it with key_down before and key_up after; a step that plays that key releases it.
        """
        return call("input_play", bagi_mcp.given(steps=steps, dt=dt))

    @reports_refusals
    def mouse_move(dx: float | None = None, dy: float | None = None, capture: bool | None = None) -> dict[str, Any]:
        """Moves the mouse axes of the running app for the next game frame, and captures or releases the cursor. dx, dy in window units, +y down."""
        return call("mouse_move", bagi_mcp.given(dx=dx, dy=dy, capture=capture))

    @reports_refusals
    def input_state() -> dict[str, Any]:
        """The mapped actions and axes and what is held now."""
        return call("input_state", {})

    @reports_refusals
    def log_mark() -> dict[str, Any]:
        """A mark of the editor's log now: {mark, warnings, errors}. Take it before a run and pass `mark` to log_since afterwards."""
        return call("log_mark", {})

    @reports_refusals
    def log_since(mark: int, level: str = "warning") -> dict[str, Any]:
        """The warnings and errors logged since a mark of log_mark (0 is the start): {lines, warnings, errors, dropped, next, truncated?}, the newest 200 lines.

        level: "warning" (warnings and errors) or "error". errors 0 and dropped 0 is a clean run; `next` is the mark for the next check.
        """
        return call("log_since", {"mark": mark, "level": level})

    run = (play, stop, step, walk_to, state_dump, state_load, status, frame_stats, frame_costs, render_quality_preview, script_profile, script_state, screenshot, device_screenshot, audio_state, audio_set, ui_tree, ui_click, ui_back, ui_type, click_at, drag_at, scene_click, scene_pick, key_down, key_up, input_action, mouse_move, input_play, input_state, log_mark, log_since)
    return {tool.__name__: tool for tool in run}


def make_guide_tool(profile: str) -> Callable[..., str]:
    """The `guide` tool over the topics of one profile of bagi_guide.py."""

    @reports_refusals
    def guide(topic: str = "start", recipe: str = "") -> str:
        """How to use these tools; read it first. No topic: what the engine is, the workflow and the list of topics.

        topic: "content", "bindings" and the others the start topic lists.
        recipe: one section of the topic, named as howto gives it; empty is the whole topic.
        """
        return bagi_guide.read(topic, profile, recipe or None)

    return guide


def make_howto_tool(profile: str) -> Callable[..., str]:
    """The `howto` tool over the recipes of one profile of bagi_guide.py: the editor's own server answers it in C++ from the table, this one is the definition
    the table is exported from and the rule the C++ answer is held to."""

    @reports_refusals
    def howto(query: str) -> str:
        """Searches the guide's recipes for what to do.

        query: words of what you want to do.
        """
        return json.dumps(bagi_guide.howto(profile, query), sort_keys=True)

    return howto


def build_server(profile: Profile, current_link: Callable[[], EditorLink]) -> MCPServer:
    """The server of a profile. `current_link` answers, on the thread that runs a tool, the link of that call."""
    if not isinstance(bagi_mcp.session, SessionRouter):
        bagi_mcp.session = SessionRouter(bagi_mcp.session)
    server = MCPServer(SERVER_NAME, instructions=profile.instructions, subscriptions=False)
    own_tools = {
        **make_script_tools(current_link),
        **make_context_tools(current_link),
        **make_command_tools(current_link),
        **make_change_tools(current_link),
        **make_history_tools(current_link),
        **make_note_tools(current_link),
        **make_job_tools(current_link),
        **make_art_tools(current_link),
        **make_asset_tools(current_link),
        **make_list_tools(current_link),
        **make_run_tools(current_link),
        **{name: reports_refusals(tool) for name, tool in bagi_mcp_scenarios.make_scenario_tools(link_call(current_link)).items()},
    }
    guide = make_guide_tool(profile.guide)
    howto = make_howto_tool(profile.guide)
    for name in profile.tools:
        if name in GUIDE_TOOLS or name in HOWTO_TOOLS:
            server.add_tool(guide if name in GUIDE_TOOLS else howto, name=name)  # not `served`: they read no editor
            continue
        tool = getattr(bagi_mcp, name) if name in CONTENT_TOOLS + EXPORT_TOOLS and name not in profile.replaces else own_tools[name]
        server.add_tool(served(current_link, tool), name=name)
    return server
