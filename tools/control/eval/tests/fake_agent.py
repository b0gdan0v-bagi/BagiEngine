#!/usr/bin/env python3
"""A stand-in for the agent CLI of the MCP eval: calls the fake editor's MCP tools and prints a stream in the shape of `claude -p --output-format stream-json`.

    fake_agent.py MCP_CONFIG_FILE PROMPT [CALLS]

It reads the editor's address and token from the config file the runner wrote, like the real CLI. The behaviour is the environment's:
FAKE_AGENT_MODE `add` (default) adds the node named by FAKE_AGENT_NODE ("Added") with CALLS (default 1) `scene_add_node` calls, `idle` calls nothing, `edit`
appends a line to the file FAKE_AGENT_EDIT (relative to its working folder, as a person's agent edits a file by hand) and calls nothing, `hang` writes its pid
and the pid of a child to the file FAKE_AGENT_PID_FILE and sleeps, `crash` prints half a stream and exits 5. A prompt that holds "cannot" ends the answer with a
`CANNOT:` line. The answer also says whether the agent saw the variables that point at an editor, whether the editor's variables are the ones of the config, and whether
`AGENTS.md` is in its working folder.
"""

import json
import os
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

HANG_SECONDS = 600
CHILD_SOURCE = f"import time\ntime.sleep({HANG_SECONDS})\n"


def post(url: str, token: str, message: dict) -> dict:
    request = urllib.request.Request(url, data=json.dumps(message).encode("utf-8"), headers={"Authorization": f"Bearer {token}", "Content-Type": "application/json"})
    with urllib.request.urlopen(request, timeout=30) as answer:
        return json.load(answer)


def emit(event: dict) -> None:
    print(json.dumps(event), flush=True)


def main() -> int:
    config = json.loads(Path(sys.argv[1]).read_text())
    prompt = sys.argv[2] if len(sys.argv) > 2 else ""
    server = next(iter(config["mcpServers"].values()))
    url, token = server["url"], server["headers"]["Authorization"].removeprefix("Bearer ")
    mode = os.environ.get("FAKE_AGENT_MODE", "add")
    emit({"type": "system", "subtype": "init", "session_id": "fake"})
    if mode == "hang":
        child = subprocess.Popen([sys.executable, "-c", CHILD_SOURCE])
        Path(os.environ["FAKE_AGENT_PID_FILE"]).write_text(f"{os.getpid()} {child.pid}")
        time.sleep(HANG_SECONDS)
        return 0
    if mode == "crash":
        emit({"type": "assistant", "message": {"id": "m1", "content": [{"type": "text", "text": "starting"}]}})
        return 5
    if mode == "edit":
        with open(os.environ["FAKE_AGENT_EDIT"], "a", encoding="utf-8") as edited:
            edited.write("<!-- by hand -->\n")
    turns = 1
    calls = int(sys.argv[3]) if len(sys.argv) > 3 else 1
    for number in range(calls if mode == "add" else 0):
        arguments = {"name": os.environ.get("FAKE_AGENT_NODE", "Added") if number == 0 else f"Extra{number}"}
        identifier = f"t{number}"
        emit({"type": "assistant", "message": {"id": f"m{number}", "content": [{"type": "tool_use", "id": identifier, "name": "mcp__bagi-editor__scene_add_node", "input": arguments}]}})
        answer = post(url, token, {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": "scene_add_node", "arguments": arguments}})
        emit({"type": "user", "message": {"content": [{"type": "tool_result", "tool_use_id": identifier, "content": answer["result"]["content"]}]}})
        turns += 1
    seen = "yes" if any(name in os.environ for name in ("BAGI_EDITOR_DIR", "BAGI_MCP_URL", "BAGI_MCP_TOKEN")) else "no"
    same = "yes" if os.environ.get("BAGI_MCP_URL") == url and os.environ.get("BAGI_MCP_TOKEN") == token else "no"
    text = f"done; editor variables seen: {seen}; mcp variables are the config's: {same}; AGENTS.md here: {'yes' if Path('AGENTS.md').is_file() else 'no'}"
    if "cannot" in prompt:
        text += "\nCANNOT: play the scene"
    emit({"type": "assistant", "message": {"id": "final", "content": [{"type": "text", "text": text}]}})
    emit({"type": "result", "subtype": "success", "is_error": False, "result": text, "num_turns": turns, "total_cost_usd": 0.0123, "usage": {"input_tokens": 100, "output_tokens": 20}})
    return 0


if __name__ == "__main__":
    sys.exit(main())
