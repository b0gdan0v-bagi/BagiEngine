"""The agent's bounded check run of scripts, the script tool that is more than one control call (tools/control/CLAUDE.md, "The tool profiles").

Takes `call(method, params)` like bagi_mcp_artgen.py, so it is tested without a server or an editor and imports no `mcp`.
"""

from typing import Any

from bagi_mcp_artgen import Call, ToolRefused
from bagi_control_client import ControlError

# A run is a check, not a session of play: its limits keep one tool call short
DEFAULT_FRAMES = 120
MAX_FRAMES = 600
MAX_CLICKS = 8
MAX_WATCHES = 16
# A button is pressed where the last draw put it, and its handler has to run before the next press
SETTLE_FRAMES = 2
CLICK_FRAMES = 2
# What one answer carries: the most scripts whose error is read, the newest log lines and the length of each
MAX_SCRIPTS = 200
MAX_LOG_LINES = 100
MAX_LINE_CHARS = 2000
# The most nodes `scene_tree` lists
MAX_TREE_NODES = 5000
SCRIPT_COMPONENT = "ScriptComponent"
WATCH_KEYS = frozenset(("node", "component", "path"))


def script_run(call: Call, frames: int = DEFAULT_FRAMES, clicks: list[str] | None = None, watch: list[dict[str, Any]] | None = None) -> dict[str, Any]:
    """Plays the edited scene for a moment and stops it again, and tells what the scripts did. An app somebody else runs is never touched.

    `call` has to reach the editor again after a lost connection, or a run could stay in Play.
    """
    clicks = clicks or []
    watch = watch or []
    _check_run(frames, clicks, watch)
    status = call("status", {})
    if not isinstance(status, dict) or status.get("runMode") != "Editor":
        raise ToolRefused("this program is a running app, not an editor: a script cannot be checked by a run here")
    if status.get("playState") != "Edit":
        raise ToolRefused("the app is already running: it is the person's, so it was not touched; ask them to press Stop, then run again")
    mark = call("script_log", {})["next"]
    try:
        # Inside: a lost answer of `play` leaves a Play too
        call("play", {})
        call("step", {"frames": SETTLE_FRAMES})
        for name in clicks:
            call("ui_click", {"name": name})
            call("step", {"frames": CLICK_FRAMES})
        call("step", {"frames": frames})
        errors, unchecked = _script_errors(call)
        watched = [_watched(call, item) for item in watch]
    finally:
        call("stop", {})
    # After the stop, so what a script's `stop` printed or failed with is there
    log = call("script_log", {"mark": mark})
    lines = log["lines"]
    answer = {
        "frames": SETTLE_FRAMES + CLICK_FRAMES * len(clicks) + frames,
        "errors": errors,
        "watched": watched,
        "log": [{"level": line["level"], "message": line["message"][:MAX_LINE_CHARS]} for line in lines[-MAX_LOG_LINES:]],
        "dropped": log["dropped"] + max(0, len(lines) - MAX_LOG_LINES),
    }
    if unchecked:
        answer["unchecked"] = unchecked
    return answer


def _check_run(frames: Any, clicks: Any, watch: Any) -> None:
    if not isinstance(frames, int) or isinstance(frames, bool) or not 1 <= frames <= MAX_FRAMES:
        raise ToolRefused(f"frames has to be 1 to {MAX_FRAMES}")
    if not isinstance(clicks, list) or len(clicks) > MAX_CLICKS or not all(isinstance(name, str) and name for name in clicks):
        raise ToolRefused(f"clicks has to be at most {MAX_CLICKS} names of UI elements")
    if not isinstance(watch, list) or len(watch) > MAX_WATCHES or not all(isinstance(item, dict) and set(item) == WATCH_KEYS for item in watch):
        raise ToolRefused(f"watch has to be at most {MAX_WATCHES} objects of exactly {{node, component, path}}")


def _script_errors(call: Call) -> tuple[list[dict[str, str]], int]:
    """The error of every script component that has one, and how many components were left unread. A Stop takes the errors back, so this is read before it."""
    nodes = call("scene_tree", {"limit": MAX_TREE_NODES})["nodes"]
    scripts = [(node, index) for node in nodes for index in range(node["components"].count(SCRIPT_COMPONENT))]
    errors = []
    for node, index in scripts[:MAX_SCRIPTS]:
        place = {"node": node["id"], "component": SCRIPT_COMPONENT}
        if index:
            place["index"] = index
        try:
            fields = call("scene_get", place)["fields"]
        except ControlError:
            continue  # a script removed it between the listing and here
        if fields.get("error"):
            errors.append({"node": node["path"], "script": fields.get("script", ""), "error": fields["error"]})
    return errors, max(0, len(scripts) - MAX_SCRIPTS)


def _watched(call: Call, item: dict[str, Any]) -> dict[str, Any]:
    """The item with the value it has now; a read the editor refuses is told beside it, so the rest of the run's answer is kept."""
    try:
        return {**item, "value": call("scene_get", dict(item))["value"]}
    except ControlError as error:
        return {**item, "error": str(error)}
