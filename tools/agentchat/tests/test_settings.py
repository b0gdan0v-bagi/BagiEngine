"""agentchat_settings: what tools/agentchat/local.json says, and what it is refused for."""

import json
from pathlib import Path

import pytest

import agentchat_backends
import agentchat_settings
from agentchat_settings import AgentSdkSettings, ClaudeCodeSettings, Settings, SettingsError, load_settings

EXAMPLE = Path(agentchat_settings.__file__).resolve().parent / "local.example.json"
SECRET = "sk-ant-api03-" + "Ab1-" * 20


def write(tmp_path, content):
    path = tmp_path / "local.json"
    path.write_text(content if isinstance(content, str) else json.dumps(content), encoding="utf-8")
    return path


def test_no_file_is_the_default_settings_and_says_so(tmp_path):
    lines = []
    assert load_settings(tmp_path / "local.json", log=lines.append) == Settings()
    assert Settings().backend == "fake"
    assert len(lines) == 1 and "local.json" in lines[0]


def test_the_default_path_is_the_machines_file(tmp_path, monkeypatch):
    path = write(tmp_path, {"backend": "fake"})
    monkeypatch.setattr(agentchat_settings, "LOCAL_SETTINGS", path)
    lines = []
    assert load_settings(log=lines.append).backend == "fake"
    assert lines == [], "a file that is there says nothing"


def test_a_file_without_keys_is_the_defaults(tmp_path):
    assert load_settings(write(tmp_path, "{}")) == Settings()


def test_a_full_file_is_read_into_its_blocks(tmp_path):
    path = write(tmp_path, {
        "backend": "agent_sdk",
        "python": "/opt/py/bin/python",
        "claude_code": {"command": ["node", "claude.js"], "model": "m1", "maxBudgetUsd": 1.5},
        "agent_sdk": {"apiKey": SECRET, "model": "m2", "maxTurns": 12, "maxBudgetUsd": 2},
    })
    assert load_settings(path) == Settings(
        backend="agent_sdk",
        python="/opt/py/bin/python",
        claude_code=ClaudeCodeSettings(command=("node", "claude.js"), model="m1", max_budget_usd=1.5),
        agent_sdk=AgentSdkSettings(api_key=SECRET, model="m2", max_turns=12, max_budget_usd=2),
    )


def test_the_command_is_a_string_or_a_list(tmp_path):
    assert load_settings(write(tmp_path, {"claude_code": {"command": "/usr/local/bin/claude"}})).claude_code.command == ("/usr/local/bin/claude",)
    assert load_settings(write(tmp_path, {})).claude_code.command == ("claude",)


def test_null_numbers_are_not_set(tmp_path):
    settings = load_settings(write(tmp_path, {"claude_code": {"maxBudgetUsd": None}, "agent_sdk": {"maxTurns": None, "maxBudgetUsd": None}}))
    assert settings.claude_code.max_budget_usd is None
    assert settings.agent_sdk.max_turns is None and settings.agent_sdk.max_budget_usd is None


BAD_FILES = [
    "{not json",
    "[]",
    {"backend": "gpt"},
    {"backend": 3},
    {"backend": ["claude_code"]},
    {"backnd": "fake"},
    {"python": 3},
    {"claude_code": []},
    {"claude_code": {"command": ""}},
    {"claude_code": {"command": []}},
    {"claude_code": {"command": ["claude", 3]}},
    {"claude_code": {"command": 3}},
    {"claude_code": {"model": 3}},
    {"claude_code": {"maxBudgetUsd": "1"}},
    {"claude_code": {"maxBudgetUsd": 0}},
    {"claude_code": {"maxBudgetUsd": True}},
    {"claude_code": {"maxTurns": 3}},
    {"agent_sdk": "key"},
    {"agent_sdk": {"apiKey": 5}},
    {"agent_sdk": {"apiKey": ["x"]}},
    {"agent_sdk": {"maxTurns": 2.5}},
    {"agent_sdk": {"maxTurns": True}},
    {"agent_sdk": {"maxTurns": -1}},
    {"agent_sdk": {"apikey": "x"}},
]


@pytest.mark.parametrize("content", BAD_FILES, ids=lambda content: str(content)[:60])
def test_a_bad_file_is_refused_naming_the_file(tmp_path, content):
    with pytest.raises(SettingsError, match="local.json"):
        load_settings(write(tmp_path, content))


def test_a_refusal_names_the_key(tmp_path):
    with pytest.raises(SettingsError, match=r"agent_sdk\.maxTurns"):
        load_settings(write(tmp_path, {"agent_sdk": {"maxTurns": "many"}}))


@pytest.mark.parametrize("content", [
    {"backend": SECRET},
    {"python": 7, "agent_sdk": {"apiKey": [SECRET]}},
    {"agent_sdk": {"apiKey": 5, "model": SECRET}},
    {"agent_sdk": {SECRET: 1}},
    {SECRET: 1},
    {"claude_code": {"command": [SECRET, 3]}},
    {"claude_code": {"model": [SECRET]}},
])
def test_a_key_never_appears_in_a_refusal(tmp_path, content):
    with pytest.raises(SettingsError) as refusal:
        load_settings(write(tmp_path, content))
    assert SECRET not in str(refusal.value)


def test_the_example_file_loads_and_is_a_real_backend():
    settings = load_settings(EXAMPLE)
    assert settings.backend in agentchat_settings.BACKENDS
    assert settings.agent_sdk.api_key == "", "the committed example holds no key"


def test_the_settings_know_the_backends_the_factory_can_make():
    assert set(agentchat_settings.BACKENDS) == {"fake", *agentchat_backends.REAL_BACKENDS}
