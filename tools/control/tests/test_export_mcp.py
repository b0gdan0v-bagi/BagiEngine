"""assets/mcp/editor.json (export_mcp.py): the editor's own MCP server runs what it reads there, so the file has to say what the Python server does."""

import asyncio
import base64
import copy
import json
import re
import sys

import pytest
from fake_control_server import FakeControlServer

import export_mcp

mcp = pytest.importorskip("mcp")

import bagi_guide  # noqa: E402
import bagi_mcp_profiles  # noqa: E402
import bagi_native_texts  # noqa: E402
from bagi_mcp_tools import APP_TOOLS, ART_TOOLS, CHANGE_TOOLS, COMMAND_TOOLS, EDITOR_RUN_TOOLS, JOB_TOOLS, GROUP_ENDING_TOOLS, NATIVE_GROUP_ENDING_TOOLS  # noqa: E402

SAMPLES = {"string": "a", "integer": 1, "number": 0.5, "boolean": True, "array": [], "object": {}}


def table() -> dict:
    return json.loads(export_mcp.OUTPUT.read_text(encoding="utf-8"))


def sample(schema: dict):
    """A value of the first type the parameter takes that is not null, the first of an enum's; a schema with no type takes any JSON (`doc_put.value`)."""
    if "enum" in schema:
        return schema["enum"][0]
    if "type" not in schema and "anyOf" not in schema:
        return {"a": 1}
    return SAMPLES[next(option["type"] for option in schema.get("anyOf", [schema]) if option["type"] != "null")]


def nullable(schema: dict) -> bool:
    return any(option.get("type") == "null" for option in schema.get("anyOf", []))


def test_the_committed_file_is_fresh():
    assert export_mcp.main(["--check"]) == export_mcp.EXIT_FRESH


def test_slim_schema_drops_the_generated_titles_but_not_a_property_called_title():
    slim = export_mcp.slim_schema({"title": "tArguments", "type": "object", "properties": {"title": {"title": "Title", "type": "string"}}, "required": ["title"]})
    assert slim == {"type": "object", "properties": {"title": {"type": "string"}}, "required": ["title"]}


def test_slim_schema_keeps_the_null_of_a_required_property():
    prop = {"anyOf": [{"type": "string"}, {"type": "null"}], "title": "Parent"}
    slim = export_mcp.slim_schema({"type": "object", "properties": {"parent": prop}, "required": ["parent"]})
    assert slim["properties"]["parent"] == {"anyOf": [{"type": "string"}, {"type": "null"}]}


def test_slim_schema_lists_an_optional_property_with_its_own_type_alone():
    prop = {"anyOf": [{"type": "integer"}, {"type": "null"}], "default": None, "title": "Limit"}
    assert export_mcp.slim_schema({"type": "object", "properties": {"limit": prop}})["properties"]["limit"] == {"type": "integer"}


def test_slim_schema_keeps_the_other_alternatives_of_an_optional_property():
    prop = {"anyOf": [{"type": "string"}, {"type": "integer"}, {"type": "null"}], "default": None}
    assert export_mcp.slim_schema({"type": "object", "properties": {"node": prop}})["properties"]["node"] == {"anyOf": [{"type": "string"}, {"type": "integer"}]}


def test_slim_schema_drops_what_the_schema_means_without_it():
    value = {"anyOf": [{"type": "boolean"}, {"type": "integer"}, {"type": "number"}, {"type": "null"}], "default": None}
    node = {"anyOf": [{"type": "string"}, {"type": "integer"}]}
    held = {"type": "object", "additionalProperties": True}
    slim = export_mcp.slim_schema({"type": "object", "properties": {"value": value, "node": node, "held": held}})["properties"]

    assert slim["value"] == {"anyOf": [{"type": "boolean"}, {"type": "number"}]}
    assert slim["node"] == node
    assert slim["held"] == {"type": "object"}


def test_slim_schema_keeps_a_default_that_is_not_null():
    prop = {"default": 1024, "title": "Max Size", "type": "integer"}
    assert export_mcp.slim_schema({"type": "object", "properties": {"max_size": prop}})["properties"]["max_size"] == {"default": 1024, "type": "integer"}


def test_the_table_has_no_title_key_and_no_null_default_in_a_schema():
    for tool in table()["tools"]:
        text = json.dumps(tool["inputSchema"])
        assert '"title"' not in text and '"default": null' not in text, tool["name"]


def test_a_changed_short_text_makes_the_file_stale(monkeypatch):
    monkeypatch.setitem(bagi_native_texts.TEXTS, "scene_save", bagi_native_texts.Text("Another description."))
    assert export_mcp.main(["--check"]) == export_mcp.EXIT_STALE


def test_the_file_serves_the_tools_of_the_editors_own_server():
    assert [tool["name"] for tool in table()["tools"]] == list(APP_TOOLS)


def test_the_file_lists_the_commands_and_the_play_between_the_context_tools_and_the_guide():
    names = [tool["name"] for tool in table()["tools"]]
    assert names[-2:] == ["guide", "howto"]
    assert tuple(names[-2 - len(EDITOR_RUN_TOOLS) : -2]) == EDITOR_RUN_TOOLS
    art_end = -2 - len(EDITOR_RUN_TOOLS)
    assert tuple(names[art_end - len(ART_TOOLS) : art_end]) == ART_TOOLS
    jobs_end = art_end - len(ART_TOOLS)
    assert tuple(names[jobs_end - len(JOB_TOOLS) : jobs_end]) == JOB_TOOLS
    assert tuple(names[jobs_end - len(JOB_TOOLS) - len(COMMAND_TOOLS) : jobs_end - len(JOB_TOOLS)]) == COMMAND_TOOLS
    assert names[names.index("viewport_screenshot") + 1] == COMMAND_TOOLS[0]


def test_howto_is_answered_from_the_table_and_the_table_carries_the_recipes_of_the_guide():
    content = table()
    tool = next(tool for tool in content["tools"] if tool["name"] == "howto")
    assert tool["run"] == export_mcp.RUN_HOWTO and tool["inputSchema"]["required"] == ["query"] and not tool["writes"] and not tool["endsGroup"]
    recipes = bagi_guide.recipes(bagi_guide.NATIVE)
    assert [(item["topic"], item["recipe"]) for item in content["recipes"]] == [(item.topic, item.recipe) for item in recipes]
    assert all(set(item) == {"topic", "recipe", "title", "keywords", "text"} for item in content["recipes"])


def test_no_served_text_of_the_table_holds_a_keyword_line():
    content = export_mcp.build()
    served = [content["scriptGuide"], *content["guide"].values(), *(item["text"] for item in content["recipes"])]
    assert all("keywords:" not in text for text in served)
    assert "keywords:" not in table()["scriptGuide"]


def test_the_window_screenshot_is_an_image_with_the_size_renamed():
    tool = next(tool for tool in table()["tools"] if tool["name"] == "screenshot")
    assert tool["run"] == export_mcp.RUN_IMAGE and tool["renames"] == {"max_size": "maxSize"}


def test_a_play_a_stop_a_load_a_command_and_the_changes_tools_end_an_open_edit_group_and_no_other_new_tool_does():
    ending = {tool["name"] for tool in table()["tools"] if tool["endsGroup"]}
    assert ending == set(GROUP_ENDING_TOOLS) & set(APP_TOOLS) | set(NATIVE_GROUP_ENDING_TOOLS)
    assert set(NATIVE_GROUP_ENDING_TOOLS) == {"play", "stop", "state_load", "scenario_run", "editor_command", "editor_changes", "editor_change_settle", "project_restore"}


def test_the_panel_tools_are_in_the_table_and_edit_no_scene():
    tools = {tool["name"]: tool for tool in table()["tools"]}
    for name in ("editor_panels", "editor_panel_set"):
        assert name in COMMAND_TOOLS and tools[name]["run"] == export_mcp.RUN_CALL and not tools[name]["writes"] and not tools[name]["endsGroup"], name
    assert tools["editor_panel_set"]["inputSchema"]["required"] == ["id", "bind", "value"]
    assert "required" not in tools["editor_panels"]["inputSchema"]


def test_the_changes_tools_are_in_the_table_and_open_no_edit_group():
    tools = {tool["name"]: tool for tool in table()["tools"]}
    for name in CHANGE_TOOLS:
        assert tools[name]["run"] == export_mcp.RUN_CALL and not tools[name]["writes"] and tools[name]["endsGroup"], name
    assert tools["editor_change_settle"]["inputSchema"]["required"] == ["action"]
    assert tools["editor_change_settle"]["inputSchema"]["properties"]["action"]["enum"] == ["keep", "revert"]
    assert "required" not in tools["editor_changes"]["inputSchema"]


def test_the_job_tools_are_in_the_table_edit_no_scene_and_bound_the_wait_below_the_call_timeout():
    tools = {tool["name"]: tool for tool in table()["tools"]}
    for name in JOB_TOOLS:
        assert tools[name]["run"] == export_mcp.RUN_CALL and not tools[name]["writes"] and not tools[name]["endsGroup"], name
    assert tools["job_status"]["inputSchema"]["required"] == ["id"]
    assert tools["job_status"]["inputSchema"]["properties"]["wait"]["maximum"] == 30
    assert tools["job_cancel"]["inputSchema"]["required"] == ["id"]
    assert "required" not in tools["job_list"]["inputSchema"]


def test_the_reflection_is_served_in_tiers_and_the_whole_of_it_is_not():
    tools = {tool["name"]: tool for tool in table()["tools"]}
    assert "schema" not in tools
    assert {"base", "creatable", "recursive", "query", "limit", "fields"} == set(tools["list_types"]["inputSchema"]["properties"])
    assert {"name", "fields"} == set(tools["describe_type"]["inputSchema"]["properties"])


def test_the_tools_never_served_are_not_in_the_file():
    names = {tool["name"] for tool in table()["tools"]}
    assert not names & {"quit", "call_method", "set_property", "batch", "pause", "resume", "set_time_scale", "app_log", "log_subscribe"}
    assert not [name for name in names if name.startswith("record_")]


def test_every_description_is_short():
    """The descriptions of the table are read by a model at each connection; the long text is the guide's."""
    for tool in table()["tools"]:
        assert len(tool["description"]) <= bagi_native_texts.MAX_DESCRIPTION, (tool["name"], len(tool["description"]))


NEXT_ROWS = {"editor_command", "play", "scene_add_node", "scene_add_component", "scene_find", "scene_duplicate_node", "scene_set", "scene_list_insert", "doc_open", "asset_import", "artgen_generate", "scenario_run", "scene_save", "doc_save"}


def test_only_the_listed_rows_carry_a_next_and_a_next_when_names_an_answer_member():
    tools = {tool["name"]: tool for tool in table()["tools"]}
    assert {name for name, tool in tools.items() if "next" in tool} == NEXT_ROWS
    assert {name for name, tool in tools.items() if "nextWhen" in tool} == {"editor_command", "scenario_run", "scene_save", "doc_save"}
    assert tools["editor_command"]["nextWhen"] == "started" and tools["scenario_run"]["nextWhen"] == "job"
    assert tools["scene_save"]["nextWhen"] == tools["doc_save"]["nextWhen"] == "notesStale"
    for name in NEXT_ROWS:
        assert 0 < len(tools[name]["next"]) <= bagi_native_texts.MAX_NEXT, name


def test_every_tool_a_next_names_is_served_and_tools_list_does_not_hold_a_next():
    tools = table()["tools"]
    served = {tool["name"] for tool in tools}
    # A name of one word (`step`) is told from prose by being a tool of some server
    known = served | export_mcp.tools_of_other_servers()
    named_by = {}
    for tool in tools:
        if "next" in tool:
            words = set(re.findall(r"\b[a-z]+(?:_[a-z]+)*\b", tool["next"]))
            named_by[tool["name"]] = {word for word in words if "_" in word or word in known}
            assert named_by[tool["name"]] <= served, (tool["name"], sorted(named_by[tool["name"]] - served))
        assert '"next":' not in json.dumps(tool["inputSchema"]), tool["name"]
    assert "step" in named_by["play"]


def test_the_guide_of_the_table_has_the_commands_topic_and_the_scripts_of_a_chat_that_plays():
    guide = table()["guide"]
    assert "commands" in guide and "editor_command" in guide["commands"]
    assert "no tool here starts" not in guide["start"] and "press Play" not in guide["scripts"]


def test_no_guide_topic_has_an_unresolved_include():
    for topic, text in table()["guide"].items():
        assert "<!-- include" not in text and "not part of this installation" not in text, topic


def test_a_call_by_the_table_is_the_call_the_python_tool_makes():
    """The C++ server's rule: the arguments are the params, renamed as the tool says, a null left out unless the schema requires the member."""
    answers = {"viewport_screenshot": {"png_base64": base64.b64encode(b"png").decode()}, "script_guide": {"text": ""}, "screenshot": {"png_base64": base64.b64encode(b"png").decode()}, "device_screenshot": {"png_base64": base64.b64encode(b"png").decode()}}
    fake = FakeControlServer(lambda method, params: answers.get(method, {}))
    link = bagi_mcp_profiles.EditorLink("127.0.0.1", fake.start(), profile=bagi_mcp_profiles.APP)
    server = bagi_mcp_profiles.build_server(bagi_mcp_profiles.APP, lambda: link)

    async def run() -> None:
        async with mcp.Client(server) as client:
            for tool in table()["tools"]:
                if tool["run"] in (export_mcp.RUN_GUIDE, export_mcp.RUN_HOWTO):
                    continue
                properties = tool["inputSchema"].get("properties", {})
                required = tool["inputSchema"].get("required", [])
                minimal = {name: None if nullable(properties[name]) else sample(properties[name]) for name in required}
                # A default of the Python tool is sent by it; the C++ server leaves it to the engine, whose default is the same, except for the
                # `defaults` of the row, which the C++ server adds itself
                defaults = {name: schema["default"] for name, schema in properties.items() if schema.get("default") is not None}
                defaults.update(tool.get("defaults", {}))
                every = {name: sample(schema) for name, schema in properties.items()}
                for arguments, sent in ((minimal, {**defaults, **minimal}), (every, {**tool.get("defaults", {}), **every})):
                    result = await client.call_tool(tool["name"], arguments)
                    assert not result.is_error, (tool["name"], result.content)
                    expected = {tool["renames"].get(name, name): value for name, value in sent.items()}
                    assert (fake.requests[-1][0], fake.requests[-1][1] or {}) == (tool["name"], expected), arguments

    try:
        asyncio.run(run())
    finally:
        link.close()
        fake.stop()


def planted(place: str, text: str) -> dict:
    """The committed table with `text` added to one served text."""
    content = copy.deepcopy(table())
    tool = next(tool for tool in content["tools"] if tool["name"] == "scene_get")
    where = {
        "topic": lambda: content["guide"].__setitem__("tools", content["guide"]["tools"] + text),
        "hint": lambda: content["hints"].__setitem__("no_scene", content["hints"]["no_scene"] + text),
        "description": lambda: tool.__setitem__("description", tool["description"] + text),
        "argument": lambda: next(iter(tool["inputSchema"]["properties"].values())).__setitem__("description", text),
        "next": lambda: tool.__setitem__("next", text),
        "instructions": lambda: content.__setitem__("instructions", content["instructions"] + text),
        "script guide": lambda: content.__setitem__("scriptGuide", content["scriptGuide"] + text),
        "prompt intro": lambda: content["prompts"][0].__setitem__("intro", content["prompts"][0]["intro"] + text),
        "prompt description": lambda: content["prompts"][0].__setitem__("description", content["prompts"][0]["description"] + text),
    }
    where[place]()
    return content


def test_the_committed_table_names_no_tool_the_editors_own_server_lacks():
    export_mcp.check_names(table())


@pytest.mark.parametrize("place", ["topic", "hint", "description", "argument", "next", "instructions", "script guide", "prompt intro", "prompt description"])
def test_a_text_that_names_a_tool_of_another_server_refuses_the_export_with_the_place_and_the_name(place):
    with pytest.raises(export_mcp.ExportError) as refused:
        export_mcp.check_names(planted(place, " Then call launch_app(editor=True)."))

    assert "`launch_app`" in str(refused.value) and "launch_app(editor=True)" in str(refused.value)


def test_a_name_that_is_an_ordinary_word_is_a_tool_only_as_a_call_in_backticks_or_after_tool():
    export_mcp.check_names(planted("topic", " In a batch of nodes, reset the connection and quit when the schema allows."))
    for text in (" batch([])", " Use `batch`.", " The tool batch runs many."):
        with pytest.raises(export_mcp.ExportError, match="batch"):
            export_mcp.check_names(planted("topic", text))


def test_in_a_hint_every_name_counts_as_a_word():
    with pytest.raises(export_mcp.ExportError, match="`reset`"):
        export_mcp.check_names(planted("hint", " Start over with reset."))


def test_main_exits_with_the_bad_text_code_and_writes_nothing(monkeypatch, tmp_path, capsys):
    content = planted("topic", " launch_app(x)")
    monkeypatch.setattr(export_mcp, "OUTPUT", tmp_path / "editor.json")
    monkeypatch.setattr(export_mcp, "build", lambda: export_mcp.check_names(content))

    assert export_mcp.main([]) == export_mcp.EXIT_BAD_TEXT
    assert "launch_app" in capsys.readouterr().err and not (tmp_path / "editor.json").exists()


def test_every_tool_the_gateway_serves_is_one_of_the_names_the_check_knows():
    known = export_mcp.tools_of_other_servers() | set(APP_TOOLS)
    served = {tool.name for tool in asyncio.run(bagi_mcp_profiles.build_server(bagi_mcp_profiles.REMOTE, lambda: None).list_tools())}
    assert served <= known, sorted(served - known)


def test_the_file_has_the_prompts_of_the_python_list_with_their_one_optional_argument():
    import bagi_native_prompts

    rows = table()["prompts"]

    assert [row["name"] for row in rows] == [prompt.name for prompt in bagi_native_prompts.PROMPTS]
    for row in rows:
        assert row["argument"]["name"] == bagi_native_prompts.ARGUMENT
        assert row["reads"] and all(set(read) == {"topic", "recipe"} for read in row["reads"])


def test_a_read_of_a_missing_recipe_refuses_the_export_with_the_bad_text_code(monkeypatch, tmp_path, capsys):
    import bagi_native_prompts

    broken = bagi_native_prompts.Prompt("broken", "T", "D.", "I.", (("tools", "no_such_recipe"),))
    monkeypatch.setattr(bagi_native_prompts, "PROMPTS", (broken,))
    monkeypatch.setattr(export_mcp, "OUTPUT", tmp_path / "editor.json")

    assert export_mcp.main([]) == export_mcp.EXIT_BAD_TEXT
    assert "broken" in capsys.readouterr().err and not (tmp_path / "editor.json").exists()
