"""The agent's script tools that are more than one control call (tools/agentchat/CLAUDE.md, "The agent's tools"): the guide of the script API
and the bounded check run.

Takes `call(method, params)` like agentchat_artgen.py, so it is tested without a server or an editor and imports no `mcp`. The lifecycle prose of
the guide is script_guide.md; every list of the API comes from the running editor's `schema`, so it names what this game really has.
"""

import sys
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "schema"))

import schema_to_luals  # noqa: E402
from agentchat_artgen import Call, ToolRefused  # noqa: E402
from bagi_control_client import ControlError  # noqa: E402
from schema_common import SCHEMA_METHOD, SchemaError, check_version  # noqa: E402

GUIDE_FILE = Path(__file__).resolve().parent / "script_guide.md"
# The factory whose types a script asks a node for
COMPONENT_BASE = "IComponent"
# The most characters of one answer: a game's schema grows, and the model's program cuts a long answer in the middle of a line
MAX_GUIDE_CHARS = 48 * 1024
CUT_NOTE = "(cut here: ask script_guide for one type)\n"
UNKNOWN_TYPE = "there is no type '{name}' in this game; call script_guide with no type for the list"

# A root has a type only while it resolves to an object, which the game's does not while the scene is edited
NO_ROOT_TYPE = "(no object while the scene is edited, so no type here; list_types with base IGame names the games)"

Types = dict[str, dict[str, Any]]

# A run is a check, not a session of play: its limits keep one tool call short
DEFAULT_FRAMES = 120
MAX_FRAMES = 600
MAX_CLICKS = 8
MAX_WATCHES = 16
# A button is pressed where the last draw put it, and its handler has to run before the next press
SETTLE_FRAMES = 2
CLICK_FRAMES = 2
# What one answer carries: the most nodes whose script error is read, the newest log lines and the length of each
MAX_SCRIPT_NODES = 200
MAX_LOG_LINES = 100
MAX_LINE_CHARS = 2000
# The most nodes `scene_tree` lists
MAX_TREE_NODES = 5000
SCRIPT_COMPONENT = "ScriptComponent"
WATCH_KEYS = frozenset(("node", "component", "path"))


def script_guide(call: Call, type: str = "") -> str:
    """With no `type` the prose and the index of the game's API, else the annotation of that type and of its ancestors."""
    schema = _schema(call)
    types = {entry["name"]: entry for entry in schema.get("types", [])}
    if not type:
        return _limited(f"{GUIDE_FILE.read_text(encoding='utf-8').strip()}\n\n{_index(schema, types)}")
    if type not in types:
        raise ToolRefused(UNKNOWN_TYPE.format(name=type))
    return _limited("\n".join(schema_to_luals.class_block(entry, types) for entry in _chain(type, types)))


def _schema(call: Call) -> dict[str, Any]:
    answer = call(SCHEMA_METHOD, {})
    if not isinstance(answer, dict):
        raise ToolRefused("the editor gave no schema")
    try:
        check_version(answer)
    except SchemaError as error:
        raise ToolRefused(str(error)) from error
    return answer


def _chain(name: str, types: Types) -> list[dict[str, Any]]:
    """The entries of a type and of its ancestors, the type first."""
    chain: list[dict[str, Any]] = []
    while name in types and types[name] not in chain:
        chain.append(types[name])
        name = types[name].get("parent", "")
    return chain


def _fields(name: str, types: Types) -> str:
    """The names of the fields a script sees on an object of the type, the ancestors' first; a hidden one is the engine's own."""
    names = [field["name"] for entry in reversed(_chain(name, types)) for field in entry["fields"] if not (field.get("attributes") or {}).get("hidden")]
    return ", ".join(names) or "(no fields)"


def _index(schema: dict[str, Any], types: Types) -> str:
    components = next((factory["derived"] for factory in schema.get("factories", []) if factory["base"] == COMPONENT_BASE), [])
    lines = ["## This game's API", "", "Call script_guide with `type` for the types of the fields and the methods of one of these, or of a type they name.", ""]
    lines += ["### Roots of `bagi.root(name)`", ""]
    lines += [f"- {root['name']}: {root.get('type') or NO_ROOT_TYPE}" for root in schema.get("roots", [])]
    lines += ["", "### Global events of `self:on(name, handler)`, with the fields of `event`", ""]
    lines += [f"- {event['name']}: {_fields(event['name'], types)}" for event in schema.get("events", [])]
    lines += ["", "### Components of `self:component(name)` and `self:find(path, name)`, with their fields", ""]
    lines += [f"- {name}: {_fields(name, types)}" for name in components]
    return "\n".join(lines) + "\n"


def _limited(text: str) -> str:
    """`text` within the limit, cut at the end of a line and saying so."""
    if len(text) <= MAX_GUIDE_CHARS:
        return text
    end = text.rfind("\n", 0, MAX_GUIDE_CHARS - len(CUT_NOTE))
    return text[: end + 1] + CUT_NOTE


def script_run(call: Call, frames: int = DEFAULT_FRAMES, clicks: list[str] | None = None, watch: list[dict[str, Any]] | None = None) -> dict[str, Any]:
    """Plays the edited scene for a moment and stops it again, and tells what the scripts did. A game somebody else runs is never touched.

    `call` has to reach the editor again after a lost connection, or a run could stay in Play.
    """
    clicks = clicks or []
    watch = watch or []
    _check_run(frames, clicks, watch)
    status = call("status", {})
    if not isinstance(status, dict) or status.get("runMode") != "Editor":
        raise ToolRefused("this program is a running game, not an editor: a script cannot be checked by a run here")
    if status.get("playState") != "Edit":
        raise ToolRefused("the game is already running: it is the person's, so it was not touched; ask them to press Stop, then run again")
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
    nodes = [node for node in call("scene_tree", {"limit": MAX_TREE_NODES})["nodes"] if SCRIPT_COMPONENT in node["components"]]
    errors = []
    for node in nodes[:MAX_SCRIPT_NODES]:
        try:
            fields = call("scene_get", {"node": node["id"], "component": SCRIPT_COMPONENT})["fields"]
        except ControlError:
            continue  # a script removed it between the listing and here
        if fields.get("error"):
            errors.append({"node": node["path"], "script": fields.get("script", ""), "error": fields["error"]})
    return errors, max(0, len(nodes) - MAX_SCRIPT_NODES)


def _watched(call: Call, item: dict[str, Any]) -> dict[str, Any]:
    """The item with the value it has now; a read the editor refuses is told beside it, so the rest of the run's answer is kept."""
    try:
        return {**item, "value": call("scene_get", dict(item))["value"]}
    except ControlError as error:
        return {**item, "error": str(error)}
