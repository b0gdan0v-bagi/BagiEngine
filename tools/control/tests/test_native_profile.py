"""The editor's own MCP server is defined in tools/control/ (bagi_mcp_profiles.py, bagi_mcp_tools.py) and exported to assets/mcp/editor.json."""

import asyncio
import json
import re

import pytest

import export_mcp


def test_the_native_server_lists_exactly_the_app_tools_in_order():
    pytest.importorskip("mcp")
    import bagi_mcp_profiles
    from bagi_mcp_tools import APP_TOOLS

    server = bagi_mcp_profiles.build_server(bagi_mcp_profiles.APP, lambda: None)
    assert [tool.name for tool in asyncio.run(server.list_tools())] == list(APP_TOOLS)


def test_the_committed_table_is_what_the_native_definitions_export():
    pytest.importorskip("mcp")
    assert export_mcp.render(export_mcp.build()) == export_mcp.OUTPUT.read_text(encoding="utf-8")


def test_the_committed_table_serves_the_commands_topic_and_the_instructions_name_the_play():
    table = json.loads(export_mcp.OUTPUT.read_text(encoding="utf-8"))
    assert "commands" in table["guide"]
    text = table["instructions"]
    assert "play" in text and "editor_command" in text
    assert "ask the person to press Play" not in text and "running the app" not in text


# Four proposed tools of the umbrella that the existing tools already answer ("The MCP server", tools/control/CLAUDE.md)
CONTEXT_NAMES_NOT_SERVED = ("get_selection", "get_viewport_screenshot", "get_recent_errors", "get_editor_context", "editor_context")
CONTEXT_TOOLS_SERVED = ("editor_selection", "viewport_screenshot", "log_since", "log_mark", "editor_state", "editor_panels", "status")


def test_the_context_has_no_tool_of_its_own_and_is_read_with_the_tools_the_guide_names():
    from bagi_mcp_tools import APP_TOOLS

    committed = {tool["name"] for tool in json.loads(export_mcp.OUTPUT.read_text(encoding="utf-8"))["tools"]}
    for name in CONTEXT_NAMES_NOT_SERVED:
        assert name not in APP_TOOLS and name not in committed, name
    for name in CONTEXT_TOOLS_SERVED:
        assert name in APP_TOOLS and name in committed, name


def test_the_instructions_are_short_and_send_the_model_to_the_topic_tools():
    pytest.importorskip("mcp")
    import bagi_mcp_profiles

    for text in (bagi_mcp_profiles.APP_INSTRUCTIONS,):
        assert len(text.encode()) <= 1500
        assert 'guide("tools")' in text
        assert "howto(query)" in text and "guide(topic, recipe)" in text


def test_the_instructions_say_that_an_answer_may_carry_a_next():
    pytest.importorskip("mcp")
    import bagi_mcp_profiles

    for text in (bagi_mcp_profiles.APP_INSTRUCTIONS,):
        assert "An answer may carry `next`" in text


def test_every_tool_the_instructions_name_is_served():
    pytest.importorskip("mcp")
    import bagi_mcp_profiles
    from bagi_mcp_tools import APP_TOOLS

    served = set(APP_TOOLS)
    for text in (bagi_mcp_profiles.APP_INSTRUCTIONS,):
        named = set(re.findall(r"\b((?:scene|doc|script|editor|log)_[a-z_]+|viewport_screenshot|content_validate|play|step|stop|status|guide|howto)\b", text))
        assert named <= served, sorted(named - served)


def test_the_guide_and_howto_tools_answer_with_no_editor_and_howto_reads_what_the_guide_serves():
    pytest.importorskip("mcp")
    import bagi_mcp_profiles
    import mcp

    server = bagi_mcp_profiles.build_server(bagi_mcp_profiles.APP, lambda: None)

    async def run():
        async with mcp.Client(server) as client:
            found = await client.call_tool("howto", {"query": "undo"})
            first = json.loads(found.content[0].text)["hits"][0]
            read = await client.call_tool("guide", {"topic": first["topic"], "recipe": first["recipe"]})
            refused = await client.call_tool("howto", {"query": "a"})
            return first, read, refused

    first, read, refused = asyncio.run(run())
    assert first["read"] == 'guide(topic="tools", recipe="undo")'
    assert read.content[0].text.startswith("## undo")
    assert refused.is_error


def test_the_whole_reflection_is_a_content_tool_that_the_editors_own_server_leaves_out():
    from bagi_mcp_tools import APP_TOOLS, CONTENT_TOOLS, NATIVE_OMITTED_TOOLS

    assert NATIVE_OMITTED_TOOLS == ("schema",)
    assert "schema" in CONTENT_TOOLS and "schema" not in APP_TOOLS
    assert {"list_types", "describe_type"} <= set(APP_TOOLS)
