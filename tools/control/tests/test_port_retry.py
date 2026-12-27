"""A port that another process took before the app bound it costs one more start, and only one (app_process.launch_app)."""

import pytest

from bagi_session import AppSession, SessionError


@pytest.fixture
def refused_starts(tmp_path, monkeypatch):
    """Makes the next N starts of the fake game find their port taken."""
    counter = tmp_path / "refused"
    monkeypatch.setenv("FAKE_GAME_PORT_TAKEN", str(counter))
    return lambda number: counter.write_text(str(number), encoding="utf-8")


def test_a_taken_port_is_replaced_once(fake_game_exe, refused_starts):
    refused_starts(1)
    session = AppSession()
    try:
        assert session.launch(str(fake_game_exe))["app"] == "Fake"
    finally:
        session.close()


def test_a_second_taken_port_is_reported_with_the_log(fake_game_exe, refused_starts):
    refused_starts(2)
    session = AppSession()
    with pytest.raises(SessionError, match="cannot listen on 127.0.0.1:"):
        session.launch(str(fake_game_exe))
