"""The editor's own MCP server is defined in tools/control/; the sidecar of tools/agentchat/ depends on it and never the other way round."""

import re
from pathlib import Path

CONTROL = Path(__file__).resolve().parents[1]
NATIVE_MODULES = ("bagi_native_tools.py", "bagi_native_prompt.py")
AGENTCHAT_IMPORT = re.compile(r"^\s*(?:import|from)\s+agentchat", re.MULTILINE)


def test_the_native_names_and_prompt_import_nothing_of_the_sidecar():
    for name in NATIVE_MODULES:
        source = (CONTROL / name).read_text(encoding="utf-8")
        assert not AGENTCHAT_IMPORT.search(source), f"{name} imports the sidecar: the native server must stand without it"
