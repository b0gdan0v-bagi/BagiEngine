#!/usr/bin/env python3
"""Writes assets/mcp/editor.json: what the editor's own MCP server (C++) serves, taken from the Python definitions, which stay the source
(tools/control/CLAUDE.md, "The tool profiles").

    .venv/bin/python tools/control/export_mcp.py [--check]

`--check` writes nothing: exit 0 when the file is what would be written, 1 when it is not, 77 without `mcp`. Exit 3, with nothing written, when a
served text is refused: a recipe of the guide that breaks its bounds (`bagi_guide.recipe_faults`, checked first and also without `mcp`), a text that
names a tool the server lacks (`check_names`) or a prompt that reads a recipe the guide lacks.
"""

import argparse
import asyncio
import inspect
import json
import re
import sys
from collections.abc import Iterator
from pathlib import Path
from typing import Any

CONTROL_DIR = Path(__file__).resolve().parent
ENGINE_ROOT = CONTROL_DIR.parents[1]
sys.path.insert(0, str(CONTROL_DIR))

OUTPUT = ENGINE_ROOT / "assets" / "mcp" / "editor.json"

# `run` of a tool: the C++ server calls the control method of the tool's name, except for these four kinds
RUN_CALL = "call"
RUN_GUIDE = "guide"  # answered from the file's guide topics, with no editor
RUN_HOWTO = "howto"  # answered from the file's recipes, with no editor
RUN_IMAGE = "image"  # the method's `png_base64` is answered as an image content
RUN_SCRIPT_GUIDE = "scriptGuide"  # the method's `text` as plain text, after the file's `scriptGuide` when the call named no type
IMAGE_TOOLS = ("viewport_screenshot", "screenshot", "device_screenshot")
SCRIPT_GUIDE_TOOLS = ("script_guide",)
# The arguments the control method names otherwise
RENAMES = {"viewport_screenshot": {"max_size": "maxSize"}, "screenshot": {"max_size": "maxSize"}, "device_screenshot": {"max_size": "maxSize"}, "scene_add_component": {"component": "type"}, "drag_at": {"to_x": "toX", "to_y": "toY"}, "asset_import": {"height_map": "heightMap", "person_agreed": "personAgreed"}, "terrain_edit": {"tile_size": "tileSize", "min_height": "minHeight", "max_height": "maxHeight"}, "terrain_paint": {"height_map": "heightMap", "tile_size": "tileSize", "min_height": "minHeight", "max_height": "maxHeight"}, "artgen_accept": {"use_on_selected": "useOnSelected"}}
# The text arguments the C++ server adds when the client gave none; the Python tool sends the same ones from its own code
DEFAULTS = {"doc_list": {"scope": "app"}, "scene_pick": {"view": "viewport"}}

EXIT_FRESH = 0
EXIT_STALE = 1
EXIT_SKIPPED = 77
EXIT_BAD_TEXT = 3


class ExportError(Exception):
    """A served text that the editor's own server must not carry."""


def slim_schema(schema: dict[str, Any]) -> dict[str, Any]:
    """The schema without what a model reads at every connection and the C++ server ignores: the generated `title` keys, for an optional
    property the `null` alternative and `default: null` (an argument left out is the same call), and what JSON Schema already means without
    it (`additionalProperties: true`, an `integer` alternative beside `number`). A required property keeps its `null`
    (`scene_move_node.parent`: null is the scene root)."""
    required = set(schema.get("required", []))
    slim = {key: value for key, value in schema.items() if key not in ("title", "properties")}
    if "properties" in schema:
        slim["properties"] = {name: _slim_property(prop, name in required) for name, prop in schema["properties"].items()}
    return slim


def _slim_property(prop: dict[str, Any], required: bool) -> dict[str, Any]:
    slim = {key: value for key, value in prop.items() if key != "title" and not (key == "additionalProperties" and value is True)}
    if {"type": "number"} in slim.get("anyOf", ()):
        slim["anyOf"] = [option for option in slim["anyOf"] if option != {"type": "integer"}]
    if required:
        return slim
    alternatives = slim.get("anyOf")
    if alternatives and any(option == {"type": "null"} for option in alternatives):
        kept = [option for option in alternatives if option != {"type": "null"}]
        del slim["anyOf"]
        if len(kept) == 1:
            slim.update(kept[0])
        else:
            slim["anyOf"] = kept
    if "default" in slim and slim["default"] is None:
        del slim["default"]
    return slim


def build() -> dict[str, Any]:
    """The content of the file. Imports `mcp`, so the caller can tell an interpreter without it from a failure."""
    import bagi_guide
    import bagi_hints
    import bagi_mcp_profiles
    import bagi_native_prompts
    import bagi_native_texts
    import bagi_scripts
    from bagi_mcp_tools import ART_WRITE_TOOLS, DENIED_BUILT_INS, GROUP_ENDING_TOOLS, GUIDE_TOOLS, HOWTO_TOOLS, NATIVE_GROUP_ENDING_TOOLS, SCENE_WRITE_TOOLS, SERVER_NAME

    # The Python definitions of the editor's own list, so a client sees the same schemas from either server; listing calls no tool, so there is no link
    profile = bagi_mcp_profiles.APP
    server = bagi_mcp_profiles.build_server(profile, lambda: None)
    runs = {
        **dict.fromkeys(GUIDE_TOOLS, RUN_GUIDE),
        **dict.fromkeys(HOWTO_TOOLS, RUN_HOWTO),
        **dict.fromkeys(IMAGE_TOOLS, RUN_IMAGE),
        **dict.fromkeys(SCRIPT_GUIDE_TOOLS, RUN_SCRIPT_GUIDE),
    }
    tools = []
    for tool in asyncio.run(server.list_tools()):
        defaults = DEFAULTS.get(tool.name)
        tools.append(
            {
                "name": tool.name,
                **({"defaults": defaults} if defaults else {}),
                # Python 3.13 strips a docstring's indentation and older ones keep it: the file must not depend on who wrote it
                "description": inspect.cleandoc(tool.description or ""),
                "inputSchema": slim_schema(tool.model_dump(mode="json", by_alias=True)["inputSchema"]),
                "run": runs.get(tool.name, RUN_CALL),
                "renames": RENAMES.get(tool.name, {}),
                "writes": tool.name in SCENE_WRITE_TOOLS + ART_WRITE_TOOLS,
                "endsGroup": tool.name in GROUP_ENDING_TOOLS + NATIVE_GROUP_ENDING_TOOLS,
            }
        )
    content = {
        "server": SERVER_NAME,
        "instructions": profile.instructions,
        "tools": bagi_native_texts.apply(tools),
        "guide": {topic: bagi_guide.read(topic, profile.guide) for topic in bagi_guide.topics(profile.guide)},
        "recipes": [
            {"topic": item.topic, "recipe": item.recipe, "title": item.title, "keywords": list(item.keywords), "text": item.text}
            for item in bagi_guide.recipes(profile.guide)
        ],
        "prompts": prompt_rows(bagi_native_prompts, {(item.topic, item.recipe) for item in bagi_guide.recipes(profile.guide)}),
        "scriptGuide": bagi_scripts.INDEX_HEAD,
        "hints": bagi_hints.hints_for(True),
        "deniedBuiltIns": list(DENIED_BUILT_INS),
    }
    check_names(content)
    return content


def prompt_rows(source: Any, recipes: set[tuple[str, str]]) -> list[dict[str, Any]]:
    """The rows of `prompts` from the module @p source (`PROMPTS`, `ARGUMENT`, `ARGUMENT_DESCRIPTION`). Raises ExportError for a read that names no
    recipe of @p recipes, as the C++ table would refuse the file."""
    rows = []
    for prompt in source.PROMPTS:
        for topic, recipe in prompt.reads:
            if (topic, recipe) not in recipes:
                raise ExportError(f"prompt {prompt.name} reads {topic}/{recipe}, a recipe the guide of the editor lacks")
        rows.append(
            {
                "name": prompt.name,
                "title": prompt.title,
                "description": prompt.description,
                "argument": {"name": source.ARGUMENT, "description": source.ARGUMENT_DESCRIPTION},
                "intro": prompt.intro,
                "reads": [{"topic": topic, "recipe": recipe} for topic, recipe in prompt.reads],
            }
        )
    return rows


def served_texts(content: dict[str, Any]) -> Iterator[tuple[str, str]]:
    """Every text of the file a model reads, with where it is: the guide, the hints, the tools' descriptions, notes of arguments and `next`, the instructions,
    the prompts' own texts and the script guide. The recipes repeat the guide and are left out."""
    for topic, text in content["guide"].items():
        yield f"guide topic {topic}", text
    for code, text in content["hints"].items():
        yield f"hint {code}", text
    for tool in content["tools"]:
        yield f"description of tool {tool['name']}", tool["description"]
        yield from ((f"{place} of tool {tool['name']}", text) for place, text in _schema_descriptions(tool["inputSchema"]))
        if "next" in tool:
            yield f"next of tool {tool['name']}", tool["next"]
    for prompt in content["prompts"]:
        yield f"title of prompt {prompt['name']}", prompt["title"]
        yield f"description of prompt {prompt['name']}", prompt["description"]
        yield f"intro of prompt {prompt['name']}", prompt["intro"]
        yield f"argument note of prompt {prompt['name']}", prompt["argument"]["description"]
    yield "instructions", content["instructions"]
    yield "script guide", content["scriptGuide"]


def _schema_descriptions(schema: Any) -> Iterator[tuple[str, str]]:
    if isinstance(schema, dict):
        for key, value in schema.items():
            if key == "description" and isinstance(value, str):
                yield "argument note", value
            else:
                yield from _schema_descriptions(value)
    elif isinstance(schema, list):
        for item in schema:
            yield from _schema_descriptions(item)


def tools_of_other_servers() -> set[str]:
    """The tools that the local server and the gateway serve and the editor's own server does not."""
    import bagi_mcp
    from bagi_mcp_tools import APP_TOOLS

    local = {tool.name for tool in asyncio.run(bagi_mcp.server.list_tools())}
    return local - set(APP_TOOLS)


def check_names(content: dict[str, Any]) -> None:
    """Raises ExportError when a served text names a tool that another server has and this one lacks: its model would call what is not there.

    A name with an underscore is a word of its own. A name that is an ordinary word (`batch`, `reset`, `schema`) is a tool only as `name(`, in backticks
    or after the word `tool`, since the text says "in a batch" otherwise; a hint is one imperative sentence, so there every name counts as a word."""
    for name in sorted(tools_of_other_servers()):
        word = re.compile(rf"(?<![\w.]){name}(?!\w)")
        call = re.compile(rf"(?<![\w.]){name}\(|`{name}`|\btool\s+{name}\b")
        for place, text in served_texts(content):
            found = (word if "_" in name or place.startswith("hint ") else call).search(text)
            if found:
                around = text[max(0, found.start() - 40) : found.end() + 40].replace("\n", " ")
                raise ExportError(f"{place} names `{name}`, a tool the editor's own server does not have: ...{around}...")


def render(content: dict[str, Any]) -> str:
    return json.dumps(content, sort_keys=True, indent=2, ensure_ascii=False) + "\n"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Writes assets/mcp/editor.json from the Python tool definitions")
    parser.add_argument("--check", action="store_true", help="write nothing, exit 1 when the file is stale")
    arguments = parser.parse_args(argv)
    # Before build(), which needs `mcp`: its skip must not let a broken recipe through
    import bagi_guide

    faults = bagi_guide.recipe_faults()
    if faults:
        for fault in faults:
            print(f"refused: {fault}", file=sys.stderr)
        return EXIT_BAD_TEXT
    try:
        text = render(build())
    except ModuleNotFoundError as error:
        if (error.name or "").split(".")[0] != "mcp":
            raise
        print(f"skipped: {error} (install tools/control/requirements.txt)", file=sys.stderr)
        return EXIT_SKIPPED
    except ExportError as error:
        print(f"refused: {error}", file=sys.stderr)
        return EXIT_BAD_TEXT
    if not arguments.check:
        OUTPUT.parent.mkdir(parents=True, exist_ok=True)
        OUTPUT.write_text(text, encoding="utf-8", newline="\n")
        return EXIT_FRESH
    if OUTPUT.is_file() and OUTPUT.read_text(encoding="utf-8") == text:
        return EXIT_FRESH
    print(f"{OUTPUT} is stale: run `python tools/control/export_mcp.py` with the venv's interpreter and commit the file", file=sys.stderr)
    return EXIT_STALE


if __name__ == "__main__":
    sys.exit(main())
