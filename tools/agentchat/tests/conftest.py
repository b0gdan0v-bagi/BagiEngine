"""Keeps the suite off this machine's own settings: a developer's local.json must not change what a test sees."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
# The control client and the fake control server of the control tools' own tests, shared as they are
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "control"))
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "control" / "tests"))

import agentchat_settings  # noqa: E402


@pytest.fixture(autouse=True)
def no_local_settings(tmp_path_factory, monkeypatch):
    monkeypatch.setattr(agentchat_settings, "LOCAL_SETTINGS", tmp_path_factory.mktemp("machine") / "local.json")
