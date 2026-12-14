"""The guide of the script API that every server with script tools answers: the prose of guide/scripts.md and an index of this game's API.

Takes `call(method, params)`, so it is tested without a server or a program and imports no `mcp`. Every list of the API comes from the running
program's `schema`, so it names what this game really has.
"""

import sys
from pathlib import Path
from typing import Any, Callable

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "schema"))

import schema_to_luals  # noqa: E402
from schema_common import SCHEMA_METHOD, SchemaError, check_version  # noqa: E402

GUIDE_FILE = Path(__file__).resolve().parent / "guide" / "scripts.md"
# The factory whose types a script asks a node for
COMPONENT_BASE = "IComponent"
# The most characters of one answer: a game's schema grows, and the model's program cuts a long answer in the middle of a line
MAX_GUIDE_CHARS = 48 * 1024
CUT_NOTE = "(cut here: ask script_guide for one type)\n"
UNKNOWN_TYPE = "there is no type '{name}' in this game; call script_guide with no type for the list"

# A root has a type only while it resolves to an object, which the game's does not while the scene is edited
NO_ROOT_TYPE = "(no object while the scene is edited, so no type here; list_types with base IGame names the games)"

Call = Callable[[str, dict[str, Any]], Any]
Types = dict[str, dict[str, Any]]


class ScriptGuideError(Exception):
    """A schema that cannot be read, or a type the game does not have."""


def script_guide(call: Call, type: str = "") -> str:
    """With no `type` the prose and the index of the game's API, else the annotation of that type and of its ancestors."""
    schema = _schema(call)
    types = {entry["name"]: entry for entry in schema.get("types", [])}
    if not type:
        return _limited(f"{GUIDE_FILE.read_text(encoding='utf-8').strip()}\n\n{_index(schema, types)}")
    if type not in types:
        raise ScriptGuideError(UNKNOWN_TYPE.format(name=type))
    return _limited("\n".join(schema_to_luals.class_block(entry, types) for entry in _chain(type, types)))


def _schema(call: Call) -> dict[str, Any]:
    answer = call(SCHEMA_METHOD, {})
    if not isinstance(answer, dict):
        raise ScriptGuideError("the program gave no schema")
    try:
        check_version(answer)
    except SchemaError as error:
        raise ScriptGuideError(str(error)) from error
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
