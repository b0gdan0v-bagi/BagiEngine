"""The editor's own MCP server is defined in tools/control/; the sidecar of tools/agentchat/ depends on it and never the other way round."""

import asyncio
import re
from pathlib import Path

import pytest

import export_mcp

CONTROL = Path(__file__).resolve().parents[1]
AGENTCHAT_IMPORT = re.compile(r"^\s*(?:import|from)\s+agentchat", re.MULTILINE)


def test_tools_control_imports_nothing_of_the_sidecar():
    for source in sorted(CONTROL.glob("*.py")):
        assert not AGENTCHAT_IMPORT.search(source.read_text(encoding="utf-8")), f"{source.name} imports the sidecar: the native server must stand without it"


def test_the_native_server_lists_exactly_the_app_tools_in_order():
    pytest.importorskip("mcp")
    import bagi_native_mcp
    from bagi_native_tools import APP_TOOLS

    server = bagi_native_mcp.build_server(bagi_native_mcp.APP, lambda: None)
    assert [tool.name for tool in asyncio.run(server.list_tools())] == list(APP_TOOLS)


def test_the_committed_table_is_what_the_native_definitions_export():
    pytest.importorskip("mcp")
    assert export_mcp.render(export_mcp.build()) == export_mcp.OUTPUT.read_text(encoding="utf-8")
