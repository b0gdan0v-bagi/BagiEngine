"""The agent command and the reader of its stream: no process is started, no model is called."""

import json
import os
import stat
import sys
from pathlib import Path

import pytest

import eval_agent
from eval_agent import AgentSettings

TOKEN = "s3cret-token-value"
URL = "http://127.0.0.1:5555/mcp"


def build(settings=None, prompt="Put a red square in the scene.", url=URL):
    return eval_agent.build_command(settings or AgentSettings(), prompt, Path("/scratch/mcp.json"), url)


# --- the command ---


def test_the_default_command_limits_the_agent_to_the_editors_mcp_and_holds_no_token():
    settings = AgentSettings(model="sonnet", max_budget_usd=0.5, server_name="ed")
    command = build(settings)

    assert command[:3] == ["claude", "-p", "--output-format"]
    assert command[command.index("--mcp-config") + 1] == "/scratch/mcp.json"
    assert command[command.index("--tools") + 1] == ""
    assert command[command.index("--allowedTools") + 1] == "mcp__ed"
    assert command[command.index("--model") + 1] == "sonnet"
    assert command[command.index("--max-budget-usd") + 1] == "0.5"
    assert "--strict-mcp-config" in command and command[command.index("--permission-mode") + 1] == "dontAsk"
    assert command[command.index("--setting-sources") + 1] == ""
    assert eval_agent.CANNOT_PREFIX in command[command.index("--append-system-prompt") + 1]
    assert TOKEN not in " ".join(command)


def test_the_project_command_differs_from_the_default_one_flag_by_flag():
    settings = AgentSettings(model="sonnet", max_budget_usd=0.5, server_name="ed")
    default = build(settings)
    command = eval_agent.build_command(settings, "Put a red square in the scene.", Path("/scratch/mcp.json"), URL, in_project=True)

    for gone in ("--mcp-config", "--strict-mcp-config", "--tools", "--setting-sources"):
        assert gone in default
    assert "--mcp-config" not in command and "--strict-mcp-config" not in command and "--tools" not in command  # the folder's own `.mcp.json` is read
    assert command[command.index("--setting-sources") + 1] == "project,local"  # the project's `AGENTS.md`, never the person's memory
    assert command[command.index("--allowedTools") + 1].split(",") == ["Read", "Edit", "Write", "Bash", "mcp__ed"]
    assert command[command.index("--permission-mode") + 1] == "acceptEdits"
    assert command[command.index("--model") + 1] == "sonnet" and command[command.index("--max-budget-usd") + 1] == "0.5"
    assert command[-2:] == ["--", "Put a red square in the scene."] and eval_agent.CANNOT_PREFIX in command[command.index("--append-system-prompt") + 1]
    assert TOKEN not in " ".join(command)


def test_a_custom_command_is_the_same_in_a_project():
    settings = AgentSettings(command_template="agent {mcp_config} -- {prompt}")
    assert eval_agent.build_command(settings, "p", Path("/c.json"), URL, in_project=True) == ["agent", "/c.json", "--", "p"]


def test_no_budget_flag_without_a_budget():
    assert "--max-budget-usd" not in build(AgentSettings())


def test_a_prompt_that_starts_with_a_dash_stays_one_argument_behind_the_separator():
    command = build(prompt="--dangerously-skip-permissions rename it")
    assert command[-2:] == ["--", "--dangerously-skip-permissions rename it"]


def test_a_custom_command_is_split_and_gets_its_placeholders_inside_arguments():
    settings = AgentSettings(command_template="python3 agent.py --url={url} --cfg {mcp_config} --model {model} -- {prompt}", model="m1")
    prompt = 'rename "A" to B; echo {url} $HOME'

    command = build(settings, prompt=prompt)

    assert command == ["python3", "agent.py", f"--url={URL}", "--cfg", "/scratch/mcp.json", "--model", "m1", "--", prompt]


def test_a_placeholder_in_the_prompt_is_not_expanded_again():
    command = build(AgentSettings(command_template="agent {prompt} {url}"), prompt="use {url}")
    assert command == ["agent", "use {url}", URL]


# --- the config and the environment ---


def test_the_config_holds_the_token_in_a_file_that_only_the_user_can_read(tmp_path):
    path = tmp_path / "mcp.json"

    eval_agent.write_mcp_config(path, URL, TOKEN, "ed")

    assert json.loads(path.read_text()) == {"mcpServers": {"ed": {"type": "http", "url": URL, "headers": {"Authorization": f"Bearer {TOKEN}"}}}}
    if sys.platform != "win32":
        assert stat.S_IMODE(os.stat(path).st_mode) == 0o600


def test_a_config_over_an_existing_open_file_is_closed_to_others_too(tmp_path):
    path = tmp_path / "mcp.json"
    path.write_text("old")
    if sys.platform != "win32":
        path.chmod(0o644)
    eval_agent.write_mcp_config(path, URL, TOKEN, "ed")
    if sys.platform != "win32":
        assert stat.S_IMODE(os.stat(path).st_mode) == 0o600


def test_the_agent_environment_lacks_what_points_at_an_editor():
    environ = {"PATH": "/bin", "HOME": "/home/x", "BAGI_EDITOR_DIR": "/e", "BAGI_MCP_URL": URL, "BAGI_MCP_TOKEN": TOKEN}
    assert eval_agent.agent_environment(environ) == {"PATH": "/bin", "HOME": "/home/x"}
    assert "BAGI_EDITOR_DIR" in environ


def test_a_project_run_gets_its_own_editor_variables_and_still_not_the_persons_folder():
    environ = {"PATH": "/bin", "BAGI_EDITOR_DIR": "/e", "BAGI_MCP_URL": "http://other/mcp", "BAGI_MCP_TOKEN": "other"}
    assert eval_agent.agent_environment(environ, (URL, TOKEN)) == {"PATH": "/bin", "BAGI_MCP_URL": URL, "BAGI_MCP_TOKEN": TOKEN}


# --- the stream ---


IMAGE_DATA = "iVBORw0KGgo" * 10


def event(kind, **members):
    return json.dumps({"type": kind, **members})


def stream_lines(final_text="Done.\nCANNOT: play the scene"):
    return [
        event("system", subtype="init", session_id="s1"),
        event("assistant", message={"id": "m1", "content": [{"type": "text", "text": "Looking."}]}),
        event("assistant", message={"id": "m1", "content": [{"type": "tool_use", "id": "t1", "name": "mcp__ed__scene_tree", "input": {}}]}),
        event("user", message={"content": [{"type": "tool_result", "tool_use_id": "t1", "content": [{"type": "text", "text": "tree é"}]}]}),
        event("assistant", message={"id": "m2", "content": [{"type": "tool_use", "id": "t2", "name": "mcp__ed__screenshot", "input": {}}]}),
        event(
            "user",
            message={
                "content": [
                    {
                        "type": "tool_result",
                        "tool_use_id": "t2",
                        "content": [{"type": "text", "text": "pic"}, {"type": "image", "source": {"type": "base64", "media_type": "image/png", "data": IMAGE_DATA}}],
                    }
                ]
            },
        ),
        event("assistant", message={"id": "m3", "content": [{"type": "text", "text": final_text}]}),
        event(
            "result",
            subtype="success",
            is_error=False,
            num_turns=3,
            result=final_text,
            total_cost_usd=0.0123,
            usage={"input_tokens": 100, "output_tokens": 40},
        ),
    ]


def test_a_stream_gives_calls_bytes_turns_cost_and_the_cannot_lines():
    run = eval_agent.parse_stream(stream_lines())

    assert run.toolCalls == ["mcp__ed__scene_tree", "mcp__ed__screenshot"]
    assert run.answerBytes == len("tree é".encode()) + len("pic") and run.imageBytes == len(IMAGE_DATA)
    assert run.turns == 3 and run.finished and not run.isError
    assert run.costUsd == 0.0123 and (run.inputTokens, run.outputTokens) == (100, 40)
    assert run.finalText.startswith("Done.") and run.couldNot == ["play the scene"]


def test_the_turns_without_a_count_are_the_distinct_assistant_messages():
    lines = [line for line in stream_lines() if json.loads(line)["type"] != "result"]
    run = eval_agent.parse_stream(lines)
    assert run.turns == 3


def test_a_stream_with_no_result_is_an_unfinished_run_with_what_it_had():
    lines = stream_lines()[:-1]
    run = eval_agent.parse_stream(lines)

    assert not run.finished and run.errorText == eval_agent.UNFINISHED_TEXT
    assert run.costUsd is None and run.inputTokens is None
    assert run.finalText.startswith("Done.") and run.couldNot == ["play the scene"]
    assert len(run.toolCalls) == 2


def test_an_error_result_keeps_its_text():
    run = eval_agent.parse_stream([event("result", subtype="error_max_budget_usd", is_error=True, result="  budget\nspent ")])
    assert run.isError and run.errorText == "budget spent" and run.finished


def test_garbage_unknown_events_and_odd_blocks_are_ignored():
    lines = [
        "not json at all",
        "",
        "[1, 2]",
        event("rate_limit_event", detail=1),
        event("assistant", message="text"),
        event("assistant", message={"id": "m1", "content": [7, {"type": "thinking"}, {"type": "tool_use"}, {"type": "future_block"}]}),
        event("user", message={"content": [{"type": "tool_result", "tool_use_id": "t", "content": 5}, "x", {"type": "other"}]}),
        event("result", num_turns="many", usage="x", total_cost_usd=True),
    ]
    run = eval_agent.parse_stream(lines)

    assert run.toolCalls == [] and run.answerBytes == 0
    assert run.turns == 1 and run.costUsd is None and run.finished


def test_a_tool_result_given_as_a_plain_string_counts_its_bytes():
    run = eval_agent.parse_stream([event("user", message={"content": [{"type": "tool_result", "tool_use_id": "t", "content": "häh"}]})])
    assert run.answerBytes == len("häh".encode())


def test_the_same_call_and_result_are_counted_once():
    block = {"type": "tool_use", "id": "t1", "name": "mcp__ed__x", "input": {}}
    result = {"type": "tool_result", "tool_use_id": "t1", "content": "four"}
    lines = [event("assistant", message={"id": "m", "content": [block]})] * 2 + [event("user", message={"content": [result]})] * 2
    run = eval_agent.parse_stream(lines)
    assert run.toolCalls == ["mcp__ed__x"] and run.answerBytes == 4
