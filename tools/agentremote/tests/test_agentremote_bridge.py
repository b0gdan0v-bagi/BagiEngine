"""The relay to a browser tab: the gateway over bagi_bridge.py and a page of the control link (fake_page.py)."""

import json

import pytest

pytest.importorskip("mcp")

import agentremote_app  # noqa: E402
from bagi_mcp_profiles import REMOTE_NOT_REACHABLE  # noqa: E402
from agentremote_tokens import TokenStore  # noqa: E402
from bagi_bridge import MAX_CLIENTS, Bridge  # noqa: E402
from fake_page import FakePage, json_answers  # noqa: E402
from game_process import free_port  # noqa: E402
from gateway_client import TIMEOUT_S, answered, call_body, post  # noqa: E402


class Page:
    """A linked page that says which one it is and keeps the calls it got."""

    def __init__(self, bridge: Bridge, name: str) -> None:
        self.name = name
        self.calls: list[tuple[str, dict | None]] = []
        self.link = FakePage(bridge.page_port, bridge.token, json_answers(self._respond))

    def _respond(self, method: str, params: dict | None):
        if method == "list_games":
            return {"active": "Fake", "games": [{"name": "Fake", "controllable": True}]}
        if method in ("status", "client_hello"):
            return {}
        self.calls.append((method, params))
        return {"page": self.name}


def test_a_call_reaches_the_linked_tab_and_says_so_while_there_is_none(serve_app, tmp_path):
    # A port of its own choosing is a new one at every link, and a token keeps the one it was issued for
    control_port = free_port()
    bridge = Bridge(control_port=control_port, page_port=0)
    bridge.start()
    pages: list[Page] = []

    def link(name: str) -> Page:
        pages.append(Page(bridge, name))
        assert bridge.wait_linked(TIMEOUT_S) == control_port
        return pages[-1]

    try:
        store = TokenStore(tmp_path / "tokens.json")
        token, _ = store.issue("alice", "127.0.0.1", control_port)
        url = serve_app(agentremote_app.create_app(store.verify))
        add = call_body("scene_add_node", {"name": "A"})

        first = link("first")
        assert json.loads(answered(post(url, token, add))) == {"page": "first"}
        assert first.calls == [("scene_add_node", {"name": "A"})]

        first.link.close()
        assert bridge.wait_unlinked(TIMEOUT_S)
        for _ in range(2):  # the call that finds the old connection dead, and the one that finds nothing to connect to
            refused = post(url, token, add).json()["result"]
            assert refused["isError"] and REMOTE_NOT_REACHABLE in refused["content"][0]["text"]

        second = link("second")
        assert json.loads(answered(post(url, token, add))) == {"page": "second"}
        assert second.calls == [("scene_add_node", {"name": "A"})]
    finally:
        for page in pages:
            page.link.close()
        bridge.stop()


def test_the_links_of_revoked_tokens_do_not_keep_a_new_one_out_of_the_bridge(serve_app, tmp_path):
    control_port = free_port()
    bridge = Bridge(control_port=control_port, page_port=0)
    bridge.start()
    page = Page(bridge, "page")
    try:
        assert bridge.wait_linked(TIMEOUT_S) == control_port
        store = TokenStore(tmp_path / "tokens.json")
        url = serve_app(agentremote_app.create_app(store.verify))

        for _ in range(MAX_CLIENTS + 1):
            token, record = store.issue("alice", "127.0.0.1", control_port)
            assert json.loads(answered(post(url, token))) == {"page": "page"}
            store.revoke(record.id)
    finally:
        page.link.close()
        bridge.stop()
