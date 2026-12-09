"""The MCP tools that edit content (the scene, the documents, validation, reflection): each sends the method of its name with the params of the protocol.

The server under test is the real bagi_mcp.py over stdio; the game is a fake control server that records what reaches it.
"""

import asyncio
import sys
from pathlib import Path

import pytest

from fake_control_server import FakeControlServer, FakeError

TOOL_DIR = Path(__file__).resolve().parent.parent

HANDSHAKE_METHODS = ("status", "list_games", "client_hello")

# (tool, arguments the model gives, method that reaches the game, exact params of that request)
ROWS = [
    ("scene_set_node", {"node": "Board", "layer": 3}, "scene_set_node", {"node": "Board", "layer": 3}),
    ("scene_set_node", {"node": 7, "layer": -1}, "scene_set_node", {"node": 7, "layer": -1}),
    ("scene_add_node", {"name": "Cell"}, "scene_add_node", {"name": "Cell"}),
    ("scene_add_node", {"name": "Cell", "parent": "Board", "index": 2}, "scene_add_node", {"name": "Cell", "parent": "Board", "index": 2}),
    ("scene_add_node", {"name": "Cell", "parent": 9}, "scene_add_node", {"name": "Cell", "parent": 9}),
    ("scene_remove_node", {"node": "Board/Cell[2]"}, "scene_remove_node", {"node": "Board/Cell[2]"}),
    ("scene_move_node", {"node": "Cell", "parent": "Board"}, "scene_move_node", {"node": "Cell", "parent": "Board"}),
    ("scene_move_node", {"node": "Cell", "parent": 4, "index": 0}, "scene_move_node", {"node": "Cell", "parent": 4, "index": 0}),
    # null is the scene root: the member stays in the request, or the move would be refused as a missing param
    ("scene_move_node", {"node": "Cell", "parent": None}, "scene_move_node", {"node": "Cell", "parent": None}),
    ("scene_rename_node", {"node": "Cell", "name": "Tile"}, "scene_rename_node", {"node": "Cell", "name": "Tile"}),
    ("scene_add_component", {"node": "Cell", "type": "SpriteRendererComponent"}, "scene_add_component", {"node": "Cell", "type": "SpriteRendererComponent"}),
    ("scene_remove_component", {"node": "Cell", "component": "TransformComponent"}, "scene_remove_component", {"node": "Cell", "component": "TransformComponent"}),
    ("scene_remove_component", {"node": "Cell", "component": "TransformComponent", "index": 0}, "scene_remove_component", {"node": "Cell", "component": "TransformComponent", "index": 0}),
    ("scene_list_insert", {"node": "Hud", "component": "CanvasComponent", "path": "elements"}, "scene_list_insert", {"node": "Hud", "component": "CanvasComponent", "path": "elements"}),
    (
        "scene_list_insert",
        {"node": "Hud", "component": "CanvasComponent", "path": "elements[0].children", "index": 1, "at": 0, "type": "UIElement"},
        "scene_list_insert",
        {"node": "Hud", "component": "CanvasComponent", "path": "elements[0].children", "index": 1, "at": 0, "type": "UIElement"},
    ),
    ("scene_list_remove", {"node": "Hud", "component": "CanvasComponent", "path": "elements", "at": 1}, "scene_list_remove", {"node": "Hud", "component": "CanvasComponent", "path": "elements", "at": 1}),
    (
        "scene_list_remove",
        {"node": "Hud", "component": "CanvasComponent", "path": "elements", "at": 0, "index": 1},
        "scene_list_remove",
        {"node": "Hud", "component": "CanvasComponent", "path": "elements", "at": 0, "index": 1},
    ),
    ("scene_snapshot", {}, "scene_snapshot", {}),
    ("scene_snapshot", {"node": "Board", "depth": 0}, "scene_snapshot", {"node": "Board", "depth": 0}),
    ("scene_put", {"node": "Board", "snapshot": {"components": [], "name": "Board"}}, "scene_put", {"node": "Board", "snapshot": {"components": [], "name": "Board"}}),
    # null is the scene root, as for scene_move_node's parent
    ("scene_put", {"node": None, "snapshot": {"children": []}}, "scene_put", {"node": None, "snapshot": {"children": []}}),
    ("undo", {}, "undo", {}),
    ("undo", {"steps": 3, "document": "config:Foo"}, "undo", {"steps": 3, "document": "config:Foo"}),
    ("redo", {}, "redo", {}),
    ("redo", {"steps": 2}, "redo", {"steps": 2}),
    ("history", {}, "history", {}),
    ("history", {"limit": 5, "document": "library:sprites"}, "history", {"limit": 5, "document": "library:sprites"}),
    ("edit_begin", {"label": "Move the tiles"}, "edit_begin", {"label": "Move the tiles"}),
    ("edit_commit", {}, "edit_commit", {}),
    ("edit_rollback", {}, "edit_rollback", {}),
    ("edit_rollback", {"force": False}, "edit_rollback", {}),
    ("edit_rollback", {"force": True}, "edit_rollback", {"force": True}),
    ("scene_pick", {"x": 0.25, "y": 0.5}, "scene_pick", {"x": 0.25, "y": 0.5}),
    ("scene_save", {}, "scene_save", {}),
]

# (tool, arguments, the code the game refuses with); the refusal reaches the model as the text of the error
REFUSALS = [
    ("edit_begin", {"label": "refused"}, "edit_open"),
    ("scene_remove_node", {"node": "Nothing"}, "node_not_found"),
]


def game(method: str, params: dict | None):
    if method == "status":
        return {"frame": 1, "manualClock": True}
    if method == "list_games":
        return {"active": "Fake", "games": [{"name": "Fake", "controllable": True}]}
    if method == "edit_begin" and (params or {}).get("label") == "refused":
        raise FakeError("edit_open", "an edit group is open")
    if method == "scene_remove_node" and (params or {}).get("node") == "Nothing":
        raise FakeError("node_not_found", "no node at 'Nothing'")
    return {}


@pytest.fixture
def server():
    fake = FakeControlServer(game)
    fake.port = fake.start()
    yield fake
    fake.stop()


def calls_after_connect(server: FakeControlServer) -> list[tuple[str, dict | None]]:
    return [request for request in server.requests if request[0] not in HANDSHAKE_METHODS]


def drive(server: FakeControlServer, calls: list[tuple[str, dict]]) -> list:
    """Calls each tool through one stdio MCP client and gives the results."""
    mcp = pytest.importorskip("mcp")
    results = []

    async def run() -> None:
        parameters = mcp.StdioServerParameters(command=sys.executable, args=[str(TOOL_DIR / "bagi_mcp.py")])
        async with mcp.Client(parameters) as client:
            assert not (await client.call_tool("connect", {"port": server.port})).is_error
            for tool, arguments in calls:
                results.append(await client.call_tool(tool, arguments))

    asyncio.run(run())
    return results


def test_every_content_tool_sends_its_method_with_the_params_of_the_protocol(server):
    results = drive(server, [(tool, arguments) for tool, arguments, _, _ in ROWS])

    for (tool, arguments, _, _), result in zip(ROWS, results, strict=True):
        assert not result.is_error, f"{tool} {arguments}: {result.content[0].text}"
    sent = calls_after_connect(server)
    assert [(method, params) for _, _, method, params in ROWS] == sent


def test_a_node_id_stays_a_number_and_digits_in_a_text_stay_a_path(server):
    drive(server, [("scene_remove_node", {"node": 7}), ("scene_remove_node", {"node": "7"})])

    sent = [params["node"] for _, params in calls_after_connect(server)]
    assert [(type(node), node) for node in sent] == [(int, 7), (str, "7")]


@pytest.mark.parametrize(("tool", "arguments", "code"), REFUSALS)
def test_a_refusal_of_the_game_reaches_the_model_as_text(server, tool, arguments, code):
    (result,) = drive(server, [(tool, arguments)])

    assert result.is_error
    assert code in result.content[0].text
