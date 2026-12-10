"""agentchat_settings: the backend named by tools/agentchat/local.json."""

import pytest

import agentchat_bridge
import agentchat_settings
from agentchat_settings import SettingsError, load_backend


def test_no_file_is_the_fake_backend_and_says_so(tmp_path):
    lines = []
    assert load_backend(tmp_path / "local.json", log=lines.append) == "fake"
    assert len(lines) == 1 and "local.json" in lines[0]


def test_the_default_path_is_the_machines_file(tmp_path, monkeypatch):
    path = tmp_path / "mine.json"
    path.write_text('{"backend": "fake"}', encoding="utf-8")
    monkeypatch.setattr(agentchat_settings, "LOCAL_SETTINGS", path)
    lines = []
    assert load_backend(log=lines.append) == "fake"
    assert lines == [], "a file that is there says nothing"


def test_a_file_without_the_key_is_the_fake_backend(tmp_path):
    path = tmp_path / "local.json"
    path.write_text("{}", encoding="utf-8")
    assert load_backend(path) == "fake"


@pytest.mark.parametrize("content", ["{not json", "[]", '{"backend": "gpt"}', '{"backend": 3}'])
def test_a_bad_file_is_refused_naming_the_file(tmp_path, content):
    path = tmp_path / "local.json"
    path.write_text(content, encoding="utf-8")
    with pytest.raises(SettingsError, match="local.json"):
        load_backend(path)


def test_the_settings_know_the_backends_the_bridge_can_make():
    assert set(agentchat_settings.BACKENDS) == set(agentchat_bridge.BACKENDS)
