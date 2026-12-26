"""The MCP tools that edit content (the scene, the documents, validation, reflection): each sends the method of its name with the params of the protocol.

The server under test is the real bagi_mcp.py over stdio; the game is a fake control server that records what reaches it.
"""

import asyncio
import sys
from pathlib import Path

import pytest

from fake_control_server import FakeControlServer, FakeError

TOOL_DIR = Path(__file__).resolve().parent.parent

HANDSHAKE_METHODS = ("status", "list_apps", "client_hello")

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
    ("scene_duplicate_node", {"node": "Cell"}, "scene_duplicate_node", {"node": "Cell"}),
    ("scene_duplicate_node", {"node": 7, "name": "Tile"}, "scene_duplicate_node", {"node": 7, "name": "Tile"}),
    ("scene_find", {"name": "Cell"}, "scene_find", {"name": "Cell"}),
    ("scene_find", {"component": "TransformComponent", "limit": 10}, "scene_find", {"component": "TransformComponent", "limit": 10}),
    # `value` is any JSON scalar: false and 0 are values, not a missing member
    ("scene_find", {"component": "RectComponent", "field": "width", "value": 0}, "scene_find", {"component": "RectComponent", "field": "width", "value": 0}),
    ("scene_find", {"component": "SpriteRendererComponent", "field": "visible", "value": False}, "scene_find", {"component": "SpriteRendererComponent", "field": "visible", "value": False}),
    ("scene_find", {"component": "TextComponent", "field": "text", "value": "Play"}, "scene_find", {"component": "TextComponent", "field": "text", "value": "Play"}),
    ("scene_find", {"component": "TransformComponent", "field": "x", "value": 1.5}, "scene_find", {"component": "TransformComponent", "field": "x", "value": 1.5}),
    # the tool says `component` as its neighbours do; the control method keeps its `type`
    ("scene_add_component", {"node": "Cell", "component": "SpriteRendererComponent"}, "scene_add_component", {"node": "Cell", "type": "SpriteRendererComponent"}),
    ("scene_remove_component", {"node": "Cell", "component": "TransformComponent"}, "scene_remove_component", {"node": "Cell", "component": "TransformComponent"}),
    ("scene_remove_component", {"node": "Cell", "component": "TransformComponent", "index": 0}, "scene_remove_component", {"node": "Cell", "component": "TransformComponent", "index": 0}),
    ("scene_move_component", {"node": "Cell", "component": "ScriptComponent", "to": 0}, "scene_move_component", {"node": "Cell", "component": "ScriptComponent", "to": 0}),
    ("scene_move_component", {"node": "Cell", "component": "ScriptComponent", "index": 1, "to": 0}, "scene_move_component", {"node": "Cell", "component": "ScriptComponent", "index": 1, "to": 0}),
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
    ("scene_import_layout", {"file": "assets/layouts/Hall.glb"}, "scene_import_layout", {"file": "assets/layouts/Hall.glb"}),
    # null and an absent parent are both the scene root, so a null is not sent
    ("scene_import_layout", {"file": "assets/layouts/Hall.glb", "parent": None}, "scene_import_layout", {"file": "assets/layouts/Hall.glb"}),
    (
        "scene_import_layout",
        {"file": "assets/layouts/Hall.glb", "parent": 4, "name": "Level"},
        "scene_import_layout",
        {"file": "assets/layouts/Hall.glb", "parent": 4, "name": "Level"},
    ),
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
    ("play", {}, "play", {}),
    ("play", {"paused": False}, "play", {"paused": False}),
    ("content_validate", {}, "content_validate", {}),
    ("content_validate", {"document": "nodeFile:Tile", "cook": True}, "content_validate", {"document": "nodeFile:Tile", "cook": True}),
    # a given False is sent: only an omitted member is left out
    ("content_validate", {"cook": False}, "content_validate", {"cook": False}),
    ("content_validate", {"project": True}, "content_validate", {"project": True}),
    ("content_validate", {"project": False, "cook": True}, "content_validate", {"project": False, "cook": True}),
    ("doc_list", {}, "doc_list", {"scope": "app"}),
    ("doc_list", {"kind": "uiDocument", "scope": "all"}, "doc_list", {"kind": "uiDocument", "scope": "all"}),
    ("doc_open", {"path": "config/nodes/Tile.xml"}, "doc_open", {"path": "config/nodes/Tile.xml"}),
    (
        "doc_open",
        {"path": "assets/materials/water.material.xml", "create": "material", "of": "Terrain"},
        "doc_open",
        {"path": "assets/materials/water.material.xml", "create": "material", "of": "Terrain"},
    ),
    ("doc_list", {"creatable": True}, "doc_list", {"scope": "app", "creatable": True}),
    ("doc_get", {"document": "config:Foo", "path": "sinks[0].minLevel"}, "doc_get", {"document": "config:Foo", "path": "sinks[0].minLevel"}),
    (
        "doc_get",
        {"document": "scene:Main", "path": "x", "node": 5, "component": "TransformComponent", "index": 0},
        "doc_get",
        {"document": "scene:Main", "path": "x", "node": 5, "component": "TransformComponent", "index": 0},
    ),
    ("doc_set", {"document": "config:Foo", "path": "a", "value": "text"}, "doc_set", {"document": "config:Foo", "path": "a", "value": "text"}),
    (
        "doc_set",
        {"document": "nodeFile:Tile", "path": "x", "value": 2.5, "node": "Child", "component": "TransformComponent", "index": 1},
        "doc_set",
        {"document": "nodeFile:Tile", "path": "x", "value": 2.5, "node": "Child", "component": "TransformComponent", "index": 1},
    ),
    ("doc_set", {"document": "config:Foo", "path": "flag", "value": False}, "doc_set", {"document": "config:Foo", "path": "flag", "value": False}),
    (
        "doc_put",
        {"document": "config:Foo", "path": "clearColor", "value": {"r": 1, "g": 0, "b": 0, "a": 1}},
        "doc_put",
        {"document": "config:Foo", "path": "clearColor", "value": {"r": 1, "g": 0, "b": 0, "a": 1}},
    ),
    (
        "doc_list_insert",
        {"document": "library:sprites", "path": "sprites", "at": 0, "value": {"name": "a"}},
        "doc_list_insert",
        {"document": "library:sprites", "path": "sprites", "at": 0, "value": {"name": "a"}},
    ),
    (
        "doc_list_insert",
        {"document": "config:LoggerConfig", "path": "sinks", "type": "FileSink"},
        "doc_list_insert",
        {"document": "config:LoggerConfig", "path": "sinks", "type": "FileSink"},
    ),
    ("doc_list_remove", {"document": "library:sprites", "path": "sprites", "at": 2}, "doc_list_remove", {"document": "library:sprites", "path": "sprites", "at": 2}),
    ("doc_snapshot", {"document": "library:sprites"}, "doc_snapshot", {"document": "library:sprites"}),
    (
        "doc_snapshot",
        {"document": "scene:Main", "path": "layer", "node": "Board", "component": "C", "index": 2},
        "doc_snapshot",
        {"document": "scene:Main", "path": "layer", "node": "Board", "component": "C", "index": 2},
    ),
    ("doc_save", {"document": "uiDocument:assets/ui/main.ui.xml"}, "doc_save", {"document": "uiDocument:assets/ui/main.ui.xml"}),
    ("get_property", {"root": "app", "path": "count"}, "get_property", {"root": "app", "path": "count"}),
    ("set_property", {"root": "app", "path": "count", "value": 3}, "set_property", {"root": "app", "path": "count", "value": 3}),
    ("call_method", {"root": "app", "method": "Reset"}, "call_method", {"root": "app", "method": "Reset"}),
    ("call_method", {"root": "app", "method": "SetObjectCount", "arguments": {"count": 4}}, "call_method", {"root": "app", "method": "SetObjectCount", "arguments": {"count": 4}}),
    ("list_types", {}, "list_types", {}),
    ("list_types", {"base": "IComponent", "recursive": False, "creatable": True}, "list_types", {"base": "IComponent", "recursive": False, "creatable": True}),
    (
        "list_types",
        {"query": "Rect", "limit": 10, "fields": ["parent", "purpose"], "recursive": None},
        "list_types",
        {"query": "Rect", "limit": 10, "fields": ["parent", "purpose"]},
    ),
    ("describe_type", {"name": "TransformComponent"}, "describe_type", {"name": "TransformComponent"}),
    ("describe_type", {"name": "TransformComponent", "fields": ["methods", "help"]}, "describe_type", {"name": "TransformComponent", "fields": ["methods", "help"]}),
    ("schema", {}, "schema", {}),
    ("script_list", {}, "script_list", {}),
    ("script_read", {"path": "assets/scripts/door.luau"}, "script_read", {"path": "assets/scripts/door.luau"}),
    ("script_write", {"path": "assets/scripts/door.luau", "text": "return {}\n"}, "script_write", {"path": "assets/scripts/door.luau", "text": "return {}\n"}),
    # an empty text is a file too: it is sent, not left out
    ("script_write", {"path": "assets/a.luau", "text": ""}, "script_write", {"path": "assets/a.luau", "text": ""}),
    # an empty `old` is sent too, for the engine to refuse
    ("script_write", {"path": "assets/a.luau", "text": "b", "old": ""}, "script_write", {"path": "assets/a.luau", "text": "b", "old": ""}),
    ("script_reload", {}, "script_reload", {}),
    ("script_reload", {"path": "assets/scripts/door.luau"}, "script_reload", {"path": "assets/scripts/door.luau"}),
    ("script_log", {}, "script_log", {}),
    # mark 0 is a mark: it is sent
    ("script_log", {"mark": 0}, "script_log", {"mark": 0}),
    ("script_profile", {}, "script_profile", {}),
    # false switches it off: it is sent
    ("script_profile", {"enable": False, "reset": True, "limit": 5}, "script_profile", {"enable": False, "reset": True, "limit": 5}),
    ("script_state", {"node": "Board"}, "script_state", {"node": "Board"}),
    # false and 0 are values: they are sent
    ("script_state", {"node": 7, "member": "turns[1]", "value": 0}, "script_state", {"node": 7, "member": "turns[1]", "value": 0}),
    ("script_state", {"node": "Board", "member": "a", "value": False}, "script_state", {"node": "Board", "member": "a", "value": False}),
    ("script_state", {"node": "Board", "member": "a", "remove": True}, "script_state", {"node": "Board", "member": "a", "remove": True}),
    # one of several scripts of a node, by its place or its file; place 0 is sent
    ("script_state", {"node": "Board", "index": 0}, "script_state", {"node": "Board", "index": 0}),
    ("script_state", {"node": "Board", "script": "assets/scripts/door.luau"}, "script_state", {"node": "Board", "script": "assets/scripts/door.luau"}),
]

# (tool, arguments, the code the game refuses with); the refusal reaches the model as the text of the error
REFUSALS = [
    ("edit_begin", {"label": "refused"}, "edit_open"),
    ("scene_remove_node", {"node": "Nothing"}, "node_not_found"),
    ("doc_open", {"path": "config/Missing.xml"}, "unknown_document"),
]


def game(method: str, params: dict | None):
    if method == "status":
        return {"frame": 1, "manualClock": True}
    if method == "list_apps":
        return {"active": "Fake", "apps": [{"name": "Fake", "controllable": True}]}
    if method == "edit_begin" and (params or {}).get("label") == "refused":
        raise FakeError("edit_open", "an edit group is open")
    if method == "doc_open" and (params or {}).get("path") == "config/Missing.xml":
        raise FakeError("unknown_document", "no document for 'config/Missing.xml'")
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
