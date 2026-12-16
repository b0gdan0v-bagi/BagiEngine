"""assets/mcp/editor.json (export_mcp.py): the editor's own MCP server runs what it reads there, so the file has to say what the Python server does."""

import asyncio
import base64
import json

import pytest
from fake_control_server import FakeControlServer

import export_mcp

mcp = pytest.importorskip("mcp")

import bagi_mcp  # noqa: E402
import bagi_native_mcp  # noqa: E402
from bagi_native_tools import APP_TOOLS, COMMAND_TOOLS, EDITOR_RUN_TOOLS, GROUP_ENDING_TOOLS, NATIVE_GROUP_ENDING_TOOLS  # noqa: E402

SAMPLES = {"string": "a", "integer": 1, "number": 0.5, "boolean": True, "array": [], "object": {}}


def table() -> dict:
    return json.loads(export_mcp.OUTPUT.read_text(encoding="utf-8"))


def sample(schema: dict):
    """A value of the first type the parameter takes that is not null."""
    return SAMPLES[next(option["type"] for option in schema.get("anyOf", [schema]) if option["type"] != "null")]


def nullable(schema: dict) -> bool:
    return any(option.get("type") == "null" for option in schema.get("anyOf", []))


def test_the_committed_file_is_fresh():
    assert export_mcp.main(["--check"]) == export_mcp.EXIT_FRESH


def test_a_changed_docstring_makes_the_file_stale(monkeypatch):
    monkeypatch.setattr(bagi_mcp.scene_save, "__doc__", "Another description.")
    assert export_mcp.main(["--check"]) == export_mcp.EXIT_STALE


def test_the_file_serves_the_tools_of_the_editors_own_server():
    assert [tool["name"] for tool in table()["tools"]] == list(APP_TOOLS)


def test_the_file_lists_the_commands_and_the_play_between_the_context_tools_and_the_guide():
    names = [tool["name"] for tool in table()["tools"]]
    assert names[-1] == "guide"
    assert tuple(names[-1 - len(EDITOR_RUN_TOOLS) : -1]) == EDITOR_RUN_TOOLS
    assert tuple(names[-1 - len(EDITOR_RUN_TOOLS) - len(COMMAND_TOOLS) : -1 - len(EDITOR_RUN_TOOLS)]) == COMMAND_TOOLS
    assert names[names.index("viewport_screenshot") + 1] == COMMAND_TOOLS[0]


def test_the_window_screenshot_is_an_image_with_the_size_renamed():
    tool = next(tool for tool in table()["tools"] if tool["name"] == "screenshot")
    assert tool["run"] == export_mcp.RUN_IMAGE and tool["renames"] == {"max_size": "maxSize"}


def test_a_play_a_stop_and_a_command_end_an_open_edit_group_and_no_other_new_tool_does():
    ending = {tool["name"] for tool in table()["tools"] if tool["endsGroup"]}
    assert ending == set(GROUP_ENDING_TOOLS) & set(APP_TOOLS) | set(NATIVE_GROUP_ENDING_TOOLS)
    assert set(NATIVE_GROUP_ENDING_TOOLS) == {"play", "stop", "editor_command"}


def test_the_panel_tools_are_in_the_table_and_edit_no_scene():
    tools = {tool["name"]: tool for tool in table()["tools"]}
    for name in ("editor_panels", "editor_panel_set"):
        assert name in COMMAND_TOOLS and tools[name]["run"] == export_mcp.RUN_CALL and not tools[name]["writes"] and not tools[name]["endsGroup"], name
    assert tools["editor_panel_set"]["inputSchema"]["required"] == ["id", "bind", "value"]
    assert "required" not in tools["editor_panels"]["inputSchema"]


def test_the_tools_never_served_are_not_in_the_file():
    names = {tool["name"] for tool in table()["tools"]}
    assert not names & {"quit", "call_method", "set_property", "batch", "pause", "resume", "set_time_scale", "game_log", "log_subscribe", "script_run"}
    assert not [name for name in names if name.startswith("record_")]


def test_every_description_of_a_command_or_run_tool_is_short():
    """The descriptions of the table are read by a model at each connection; the long text is the guide's."""
    for tool in table()["tools"]:
        if tool["name"] in COMMAND_TOOLS + EDITOR_RUN_TOOLS:
            assert len(tool["description"]) <= 400, (tool["name"], len(tool["description"]))


def test_the_guide_of_the_table_has_the_commands_topic_and_the_scripts_of_a_chat_that_plays():
    guide = table()["guide"]
    assert "commands" in guide and "editor_command" in guide["commands"]
    assert "no tool here starts" not in guide["start"] and "press Play" not in guide["scripts"]


def test_no_guide_topic_has_an_unresolved_include():
    for topic, text in table()["guide"].items():
        assert "<!-- include" not in text and "not part of this installation" not in text, topic


def test_a_call_by_the_table_is_the_call_the_python_tool_makes():
    """The C++ server's rule: the arguments are the params, renamed as the tool says, a null left out unless the schema requires the member."""
    answers = {"viewport_screenshot": {"png_base64": base64.b64encode(b"png").decode()}, "script_guide": {"text": ""}, "screenshot": {"png_base64": base64.b64encode(b"png").decode()}}
    fake = FakeControlServer(lambda method, params: answers.get(method, {}))
    link = bagi_native_mcp.EditorLink("127.0.0.1", fake.start(), profile=bagi_native_mcp.APP)
    server = bagi_native_mcp.build_server(bagi_native_mcp.APP, lambda: link)

    async def run() -> None:
        async with mcp.Client(server) as client:
            for tool in table()["tools"]:
                if tool["run"] == export_mcp.RUN_GUIDE:
                    continue
                properties = tool["inputSchema"].get("properties", {})
                required = tool["inputSchema"].get("required", [])
                minimal = {name: None if nullable(properties[name]) else sample(properties[name]) for name in required}
                # A default of the Python tool is sent by it; the C++ server leaves it to the engine, whose default is the same
                defaults = {name: schema["default"] for name, schema in properties.items() if schema.get("default") is not None}
                every = {name: sample(schema) for name, schema in properties.items()}
                for arguments, sent in ((minimal, {**defaults, **minimal}), (every, every)):
                    result = await client.call_tool(tool["name"], arguments)
                    assert not result.is_error, (tool["name"], result.content)
                    expected = {tool["renames"].get(name, name): value for name, value in sent.items()}
                    assert (fake.requests[-1][0], fake.requests[-1][1] or {}) == (tool["name"], expected), arguments

    try:
        asyncio.run(run())
    finally:
        link.close()
        fake.stop()
