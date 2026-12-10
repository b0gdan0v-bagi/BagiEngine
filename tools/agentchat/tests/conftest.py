"""Keeps the suite off this machine's own settings: a developer's local.json must not change what a test sees."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import agentchat_settings  # noqa: E402


@pytest.fixture(autouse=True)
def no_local_settings(tmp_path_factory, monkeypatch):
    monkeypatch.setattr(agentchat_settings, "LOCAL_SETTINGS", tmp_path_factory.mktemp("machine") / "local.json")
