"""The token store (agentremote_tokens.py)."""

import json
import os
import stat
import sys
import threading

import pytest

import agentremote_tokens
from agentremote_tokens import StoreError, TokenStore


def test_the_file_holds_no_token_is_private_and_the_token_reaches_its_record_only(tmp_path):
    path = tmp_path / "tokens.json"
    store = TokenStore(path)

    token, record = store.issue("alice", "127.0.0.1", 8765)
    other, _ = store.issue("bob", "::1", 8766)

    text = path.read_text(encoding="utf-8")
    assert token not in text and other not in text
    assert store.verify(token) == record and (record.user, record.port) == ("alice", 8765)
    assert store.verify(other).user == "bob"
    assert store.verify(token + "x") is None and store.verify("") is None and store.verify(record.sha256) is None
    if sys.platform != "win32":
        assert stat.S_IMODE(os.stat(path).st_mode) == 0o600
    assert sorted(entry.name for entry in tmp_path.iterdir()) == ["tokens.json", "tokens.json.lock"], "no temporary file is left"


def test_a_revocation_holds_for_a_store_that_has_already_read_the_file(tmp_path):
    path = tmp_path / "tokens.json"
    token, record = TokenStore(path).issue("alice", "localhost", 8765)
    serving = TokenStore(path)
    assert serving.verify(token) == record

    assert TokenStore(path).revoke(record.id)

    assert serving.verify(token) is None
    assert not TokenStore(path).revoke(record.id) and not TokenStore(path).revoke("no such id")
    assert serving.records()[0].revoked


def test_a_token_with_no_editor_is_the_users_tab_and_keeps_that_over_a_read(tmp_path):
    path = tmp_path / "tokens.json"
    token, record = TokenStore(path).issue("alice")

    assert (record.host, record.port) == (None, None)
    assert TokenStore(path).verify(token) == record


@pytest.mark.parametrize("host, port", [(None, 8765), ("127.0.0.1", None), ("192.168.0.5", 8765), ("0.0.0.0", 8765), ("example.com", 8765), ("", 8765), ("127.0.0.1", 0), ("127.0.0.1", 70000), ("127.0.0.1", "8765")])
def test_an_editor_that_is_not_a_loopback_host_and_a_port_is_refused(tmp_path, host, port):
    with pytest.raises(StoreError):
        TokenStore(tmp_path / "tokens.json").issue("alice", host, port)
    assert not list(tmp_path.iterdir())


def test_a_file_that_does_not_parse_denies_everyone_and_is_not_written_over(tmp_path):
    path = tmp_path / "tokens.json"
    store = TokenStore(path)
    token, _ = store.issue("alice", "127.0.0.1", 8765)
    good = json.loads(path.read_text(encoding="utf-8"))
    elsewhere = {**good, "tokens": [{**good["tokens"][0], "host": "10.0.0.1"}]}
    assert store.verify(token)

    for broken in ("", "{", "[]", "[" * 100_000, json.dumps({**good, "version": 2}), json.dumps(elsewhere)):
        path.write_text(broken, encoding="utf-8")
        assert store.verify(token) is None, broken[:40]
        with pytest.raises(StoreError):
            store.issue("bob", "127.0.0.1", 8766)
        assert path.read_text(encoding="utf-8") == broken

    path.write_text(json.dumps(good), encoding="utf-8")
    assert store.verify(token)


def test_issues_at_the_same_time_all_stay(tmp_path):
    path = tmp_path / "tokens.json"
    tokens: list[str] = []

    def issue() -> None:
        store = TokenStore(path)
        for _ in range(5):
            tokens.append(store.issue("alice", "127.0.0.1", 8765)[0])

    threads = [threading.Thread(target=issue) for _ in range(4)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join(30)

    assert len(tokens) == 20 and all(TokenStore(path).verify(token) for token in tokens)


def test_the_lock_file_of_a_killed_command_blocks_nothing(tmp_path):
    path = tmp_path / "tokens.json"
    (tmp_path / "tokens.json.lock").touch()

    token, record = TokenStore(path).issue("alice", "127.0.0.1", 8765)

    assert TokenStore(path).revoke(record.id) and TokenStore(path).verify(token) is None


def test_a_change_gives_up_while_another_holds_the_lock(tmp_path, monkeypatch):
    path = tmp_path / "tokens.json"
    token, record = TokenStore(path).issue("alice", "127.0.0.1", 8765)
    with TokenStore(path)._locked():
        monkeypatch.setattr(agentremote_tokens, "LOCK_WAIT_S", 0.05)
        with pytest.raises(StoreError, match="held by another command"):
            TokenStore(path).revoke(record.id)
    assert TokenStore(path).verify(token) == record


def test_a_revocation_waits_for_a_reader_that_holds_the_file_and_the_file_stays_private(tmp_path, monkeypatch):
    path = tmp_path / "tokens.json"
    token, record = TokenStore(path).issue("alice", "127.0.0.1", 8765)
    real_replace = os.replace
    refusals = [PermissionError("in use")] * 2

    def replace(source, target):
        if refusals:
            raise refusals.pop()
        real_replace(source, target)

    monkeypatch.setattr(os, "replace", replace)

    assert TokenStore(path).revoke(record.id)

    assert not refusals and TokenStore(path).verify(token) is None
    if sys.platform != "win32":
        assert stat.S_IMODE(os.stat(path).st_mode) == 0o600
