"""assets/mcp/editor.json (export_mcp.py): the editor's own MCP server runs what it reads there, so the file has to say what the Python server does."""

import asyncio
import base64
import json

import pytest
from fake_control_server import FakeControlServer

import export_mcp

mcp = pytest.importorskip("mcp")

# export_mcp puts tools/agentchat on the path
import agentchat_mcp  # noqa: E402
import bagi_mcp  # noqa: E402
from agentchat_tools import APP_TOOLS  # noqa: E402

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


def test_editor_context_is_a_plain_read_of_the_method_of_its_name():
    row = next(tool for tool in table()["tools"] if tool["name"] == "editor_context")
    assert (row["run"], row["writes"], row["inputSchema"].get("properties", {}), row["renames"]) == (export_mcp.RUN_CALL, False, {}, {})


def test_no_guide_topic_has_an_unresolved_include():
    for topic, text in table()["guide"].items():
        assert "<!-- include" not in text and "not part of this installation" not in text, topic


def test_a_call_by_the_table_is_the_call_the_python_tool_makes():
    """The C++ server's rule: the arguments are the params, renamed as the tool says, a null left out unless the schema requires the member."""
    answers = {"viewport_screenshot": {"png_base64": base64.b64encode(b"png").decode()}, "script_guide": {"text": ""}}
    fake = FakeControlServer(lambda method, params: answers.get(method, {}))
    link = agentchat_mcp.EditorLink("127.0.0.1", fake.start(), profile=agentchat_mcp.APP)
    server = agentchat_mcp.build_server(agentchat_mcp.APP, lambda: link)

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
