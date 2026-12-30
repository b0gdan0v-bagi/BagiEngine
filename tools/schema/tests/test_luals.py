"""schema_to_luals on a hand-written schema of what a script sees; no language server is run."""

import json

import pytest
from schema_support import FIXTURES

import schema_to_luals as luals
from schema_common import EXIT_BAD_USAGE, EXIT_PASSED, SchemaError


@pytest.fixture
def script_schema() -> dict:
    return json.loads((FIXTURES / "schema_script.json").read_text(encoding="utf-8"))


@pytest.fixture
def stubs(script_schema) -> str:
    return luals.build_stubs(script_schema)


def lines_of(text: str) -> list[str]:
    return [line.strip() for line in text.splitlines()]


@pytest.mark.parametrize(
    "line",
    [
        "---@meta",
        "---@class Player : Actor",
        "---@field hp integer # Hit points, zero is dead",
        "---@field speed number # read-only",
        "---@field secret string # hidden: cannot be written",
        '---@field mode "Idle"|"Run"',
        "---@field weapon Weapon",
        "---@field unknown any",
        "---@field items string[] # not a value: read by path with bagi.get",
        '---@field history ("Idle"|"Run")[] # not a value: read by path with bagi.get',
        "---@field slots table<string, integer> # not a value: read by path with bagi.get",
        "---@field target Weapon|nil # not a value: read by path with bagi.get",
        "---@field nickname string|nil",
        "---@field position Vec3",
        "---@field tint Color",
        "---@field custom any",
        "---@field orbit Vec3d",
        "---@field basis any",
        "---@field choice any",
        "---@alias Vec3 vector",
        "---@class Quat",
    ],
)
def test_a_type_is_a_class_with_its_fields(stubs, line):
    assert line in lines_of(stubs)


@pytest.mark.parametrize(("name", "fields"), [("Vec2d", "xy"), ("Vec3d", "xyz"), ("Vec4d", "xyzw"), ("Quatd", "xyzw")])
def test_a_double_math_type_is_a_table_class_and_no_vector(stubs, name, fields):
    assert f"---@class {name}\n" + "".join(f"---@field {field} number\n" for field in fields) + "\n" in stubs
    assert f"---@alias {name} " not in stubs


def test_a_method_stub_names_its_parameters_and_result(stubs):
    assert "    ---@param to Vec2\n    ---@param end_? number\n    ---@return boolean\n    function Player:Move(to, end_) end\n" in stubs
    assert "    ---@param self_ string\n    ---@return string|nil\n    function Player:Describe(self_) end\n" in stubs
    assert "    ---@param amount integer\n    function Actor:Heal(amount) end\n" in stubs
    assert "    ---@param to Vec3d\n    ---@return Quatd\n    function Player:Warp(to) end\n" in stubs


def test_only_the_ascii_blanks_of_a_tooltip_are_folded(script_schema):
    # ScriptGuide.cpp writes the same annotations and knows no other blank
    script_schema["types"] = [{"name": "Sign", "fields": [{"name": "text", "type": {"kind": "string"}, "attributes": {"tooltip": " 5\u00a0m \n\u0085wide "}}], "methods": []}]
    assert "---@field text string # 5\u00a0m \u0085wide" in luals.build_stubs(script_schema).split("\n")


def test_only_what_a_script_can_call_has_a_stub(stubs):
    # Reset is a field of the parent, Rebase takes a Mat4d, Hidden is not callable
    for name in ("Reset", "Rebase", "Hidden"):
        assert f":{name}(" not in stubs


def test_a_struct_and_a_list_cross_to_a_script(stubs):
    assert "    ---@param weapon Weapon\n    function Player:Equip(weapon) end\n" in stubs
    assert "    ---@return string[]\n    function Player:Inventory() end\n" in stubs


def test_links_and_the_types_that_hold_them_follow_the_rule_of_the_host():
    node = {"kind": "node"}
    const_node = {"kind": "node", "constPointee": True}

    def held(name: str) -> dict:
        return {"kind": "object", "object": name}

    def listed(element: dict) -> dict:
        return {"kind": "list", "element": element}

    def method(name: str, params: dict, result: dict) -> dict:
        return {"name": name, "callable": True, "params": [{"name": key, "type": desc} for key, desc in params.items()], "result": result}

    def entry(name: str, fields: dict, methods: list | None = None) -> dict:
        return {"name": name, "fields": [{"name": key, "type": desc} for key, desc in fields.items()], "methods": methods or []}

    door = {"kind": "component", "object": "DoorComponent"}
    void = {"kind": "void"}
    methods = [
        method("Cast", {"skip": const_node}, listed(held("Hit"))),
        method("Open", {"by": {"kind": "uint64", "object": "NodeId"}}, door),
        method("Grow", {"from": held("Branch")}, node),
        method("Owner", {}, const_node),
        method("Owners", {}, listed(held("Seen"))),
        method("Pack", {"sack": held("Sack")}, void),
        method("Lost", {"what": held("Nowhere")}, void),
    ]
    types = [
        entry("Hit", {"node": node, "trail": listed(node), "near": {"kind": "optional", "element": node}}),
        entry("Branch", {"children": listed(held("Branch"))}),
        entry("Bag", {"counts": {"kind": "map", "key": {"kind": "string"}, "element": {"kind": "int32"}}}),
        entry("Sack", {"bags": listed(held("Bag"))}),
        entry("Seen", {"by": const_node}),
        entry("DoorComponent", {}),
        entry("World", {}, methods),
    ]

    text = luals.build_stubs({"version": 1, "types": types})

    assert "    ---@param skip ScriptNode\n    ---@return Hit[]\n    function World:Cast(skip) end\n" in text
    assert "    ---@param by ScriptNode\n    ---@return DoorComponent|nil\n    function World:Open(by) end\n" in text
    assert "    ---@param from Branch\n    ---@return ScriptNode|nil\n    function World:Grow(from) end\n" in text
    for name in ("Owner", "Owners", "Pack", "Lost"):
        assert f":{name}(" not in text
    assert "---@field node? ScriptNode|nil\n" in text
    assert "---@field trail? ScriptNode[]\n" in text
    assert "---@field near? ScriptNode|nil\n" in text


def test_the_fields_of_a_calls_struct_are_optional_keys_read_directly():
    def held(name: str) -> dict:
        return {"kind": "object", "object": name}

    def listed(element: dict) -> dict:
        return {"kind": "list", "element": element}

    def entry(name: str, fields: dict, methods: list | None = None, parent: str | None = None) -> dict:
        return {"name": name, "parent": parent, "fields": [{"name": key, "type": desc} for key, desc in fields.items()], "methods": methods or []}

    text_list = listed({"kind": "string"})
    methods = [
        {"name": "Take", "callable": True, "params": [{"name": "order", "type": {"kind": "optional", "element": held("Order")}}], "result": {"kind": "void"}},
        {"name": "Report", "callable": True, "params": [], "result": listed(held("Report"))},
        {"name": "Hidden", "callable": False, "params": [{"name": "plain", "type": held("Plain")}], "result": {"kind": "void"}},
    ]
    types = [
        entry("Order", {"tags": text_list, "lines": listed(held("Line"))}, parent="Ticket"),
        entry("Ticket", {"notes": text_list}),
        entry("Line", {"count": {"kind": "int32"}}),
        entry("Report", {"rows": text_list}),
        entry("Plain", {"items": text_list}),
        entry("World", {"log": text_list}, methods),
    ]

    lines = lines_of(luals.build_stubs({"version": 1, "types": types}))

    for line in ("---@field tags? string[]", "---@field lines? Line[]", "---@field notes? string[]", "---@field count? integer", "---@field rows? string[]"):
        assert line in lines
    for name in ("items", "log"):
        assert f"---@field {name} string[] # not a value: read by path with bagi.get" in lines


@pytest.mark.parametrize("line", ["---@class ScriptSelf", "function ScriptSelf:component(type, script) end", "function ScriptSelf:find(path, type, script) end", "function ScriptSelf:on(event, handler) end"])
def test_the_methods_of_a_script_instance_are_named(stubs, line):
    assert line in lines_of(stubs)


def test_the_node_class_and_the_calls_that_give_one_are_declared(stubs):
    # The names a script calls (LuauBinding.cpp); the bytes are held to ScriptGuide.cpp's by the MCP smoke
    lines = lines_of(stubs)
    for line in ("---@class ScriptNode", "function ScriptNode:component(type, script) end", "function ScriptNode:node(path) end", "function ScriptNode:exists() end", "function ScriptNode:remove() end"):
        assert line in lines
    for line in ("function ScriptSelf:node(path) end", "function ScriptSelf:spawn(file, parent, name) end", "function ScriptSelf:clone(source, parent, name) end"):
        assert line in lines
    assert lines.index("local ScriptSelf = {}") < lines.index("function ScriptSelf:spawn(file, parent, name) end")


def test_the_calls_between_scripts_and_the_element_by_name_are_declared(stubs):
    lines = lines_of(stubs)
    for line in ("function ScriptSelf:listen(name, handler) end", "function ScriptSelf:emit(name, ...) end", "function ScriptNode:call(method, ...) end", "function ScriptNode:callScript(script, method, ...) end",
                 "function ScriptNode:element(name) end", "function ScriptSelf:element(name) end", "function ScriptSelf:sceneSystem(name) end"):
        assert line in lines
    assert lines.index("local ScriptNode = {}") < lines.index("function ScriptNode:call(method, ...) end")


def test_the_ui_element_class_has_the_component_call_without_a_reflected_method(script_schema):
    script_schema["types"] = [{"name": "UIElement", "fields": [], "methods": []}]
    stubs = luals.build_stubs(script_schema)
    assert "    local UIElement = {}\n\n    ---The component of that type of the element, nil when it has none.\n" in stubs
    assert "    function UIElement:component(type) end\nend\n" in stubs


def test_a_type_without_methods_declares_no_local(stubs):
    assert "local Weapon" not in stubs
    assert "local Player = {}" in stubs


def test_every_root_is_an_overload_of_bagi_root(stubs):
    expected = '---@overload fun(name: "game"): Player\n---@overload fun(name: "world"): userdata\n---@param name string\n---@return userdata\nfunction bagi.root(name) end\n'
    assert expected in stubs


def test_the_input_library_is_declared(stubs):
    # The names a script calls (LuauBinding.cpp); the bytes are held to ScriptGuide.cpp's by the MCP smoke
    methods = ("down(action)", "axis(axis)", "captureCursor()", "releaseCursor()")
    for line in ("---@class inputlib", "input = {}", *(f"function input:{method} end" for method in methods)):
        assert line in lines_of(stubs)


def test_the_store_is_declared_after_the_table_it_is_in(stubs):
    # The names a script calls (LuauBinding.cpp); the bytes are held to ScriptGuide.cpp's by the MCP smoke
    lines = lines_of(stubs)
    for line in ("function bagi.store.get(name, default) end", "function bagi.store.set(name, value) end", "function bagi.store.clear() end"):
        assert line in lines
    assert lines.index("bagi = {}") < lines.index("bagi.store = {}")


def test_the_vars_library_is_declared_after_the_table_it_is_in(stubs):
    # The names a script calls (LuauBinding.cpp)
    lines = lines_of(stubs)
    for line in ("function bagi.vars.get(name, default) end", "function bagi.vars.set(name, value) end"):
        assert line in lines
    assert lines.index("bagi = {}") < lines.index("bagi.vars = {}")


def test_the_app_library_is_declared_after_the_table_it_is_in(stubs):
    # The names a script calls (LuauBinding.cpp)
    lines = lines_of(stubs)
    for line in ("function bagi.audio.volume(bus) end", "function bagi.audio.setVolume(bus, level) end", "function bagi.audio.muted(bus) end",
                 "function bagi.audio.setMuted(bus, muted) end", "function bagi.theme.get() end", "function bagi.theme.set(name) end",
                 "function bagi.quality.get() end", "function bagi.quality.set(name) end",
                 "function bagi.takeBack() end"):
        assert line in lines
    assert lines.index("bagi = {}") < lines.index("bagi.audio = {}")
    assert lines.index("bagi = {}") < lines.index("bagi.theme = {}")
    assert lines.index("bagi = {}") < lines.index("bagi.quality = {}")


def test_the_turn_library_is_declared_after_the_table_it_is_in(stubs):
    # The names a script calls (LuauBinding.cpp)
    lines = lines_of(stubs)
    for line in ("function bagi.turn.of(degrees) end", "function bagi.turn.about(axis, degrees) end", "function bagi.turn.mul(a, b) end"):
        assert line in lines
    assert lines.index("bagi = {}") < lines.index("bagi.turn = {}")


def test_a_field_of_a_turn_takes_degrees_unless_it_is_read_only(script_schema):
    quat = {"kind": "opaque", "object": "Quat"}
    fields = [{"name": "rotation", "type": quat}, {"name": "rest", "type": quat, "attributes": {"readonly": True}}]
    script_schema["types"].append({"name": "Spinner", "fields": fields, "methods": []})
    lines = lines_of(luals.build_stubs(script_schema))
    assert "---@field rotation Quat|number|vector" in lines
    assert "---@field rest Quat # read-only" in lines


def test_the_charts_library_is_declared_after_the_table_it_is_in(stubs):
    # The names a script calls (LuauBinding.cpp)
    lines = lines_of(stubs)
    for line in (
        "function bagi.charts.add(name, x, y) end",
        "function bagi.charts.limit(name, n) end",
        "function bagi.charts.clear(name) end",
        "function bagi.charts.grid(name, columns, rows, x0, x1, y0, y1) end",
        "function bagi.charts.cell(name, column, row, value) end",
    ):
        assert line in lines
    assert lines.index("bagi = {}") < lines.index("bagi.charts = {}")


def test_the_order_of_types_and_roots_does_not_show(script_schema, stubs):
    script_schema["types"].reverse()
    script_schema["roots"].reverse()
    assert luals.build_stubs(script_schema) == stubs


def test_another_schema_version_is_refused(script_schema):
    script_schema["version"] += 1
    with pytest.raises(SchemaError):
        luals.build_stubs(script_schema)


def test_the_command_writes_the_file(tmp_path, monkeypatch, stubs):
    out = tmp_path / "stubs" / "bagi.d.lua"
    monkeypatch.setattr("sys.argv", ["schema_to_luals.py", str(FIXTURES / "schema_script.json"), "--out", str(out)])
    assert luals.main() == EXIT_PASSED
    assert out.read_text(encoding="utf-8") == stubs


def test_the_command_reports_a_schema_it_cannot_read(tmp_path, monkeypatch, capsys):
    monkeypatch.setattr("sys.argv", ["schema_to_luals.py", str(tmp_path / "absent.json")])
    assert luals.main() == EXIT_BAD_USAGE
    assert "error:" in capsys.readouterr().err
