"""The short texts of the editor's own MCP server (bagi_native_texts.py) and the guide topic `tools` that carries what they leave out."""

import re

import pytest

import bagi_guide
import bagi_native_texts as texts
from bagi_native_texts import MAX_DESCRIPTION, MAX_NEXT, MAX_NOTE, TEXTS, Text
from bagi_native_tools import APP_TOOLS, CONTENT_TOOLS, NATIVE_OMITTED_TOOLS
from test_guide import CALL, REPOSITORY_REFERENCE


def tool(name: str, **properties: dict) -> dict:
    return {"name": name, "description": "the docstring", "inputSchema": {"type": "object", "properties": properties}}


def test_apply_replaces_the_description_and_adds_the_note_of_an_argument(monkeypatch):
    monkeypatch.setattr(texts, "TEXTS", {"scene_get": Text("Short.", {"path": "one field"})})

    [result] = texts.apply([tool("scene_get", node={"type": "string"}, path={"type": "string"})])

    assert result["description"] == "Short."
    assert result["inputSchema"]["properties"] == {"node": {"type": "string"}, "path": {"type": "string", "description": "one field"}}


def test_a_tool_without_a_row_keeps_its_own_text(monkeypatch):
    monkeypatch.setattr(texts, "TEXTS", {})

    assert texts.apply([tool("guide")]) == [tool("guide")]


def test_a_note_for_an_argument_the_tool_lacks_is_an_error(monkeypatch):
    monkeypatch.setattr(texts, "TEXTS", {"scene_get": Text("Short.", {"nothing": "x"})})

    with pytest.raises(ValueError, match="no argument nothing"):
        texts.apply([tool("scene_get", node={"type": "string"})])


def test_a_row_for_a_tool_that_is_not_served_is_an_error(monkeypatch):
    monkeypatch.setattr(texts, "TEXTS", {"gone": Text("Short.")})

    with pytest.raises(ValueError, match="not served: gone"):
        texts.apply([tool("scene_get")])


def test_a_description_over_the_limit_fails():
    with pytest.raises(ValueError, match="description"):
        Text("x" * (MAX_DESCRIPTION + 1))


def test_a_note_over_the_limit_fails():
    with pytest.raises(ValueError, match="note"):
        Text("Short.", {"path": "x" * (MAX_NOTE + 1)})


def test_a_next_over_the_limit_fails():
    with pytest.raises(ValueError, match="next"):
        Text("Short.", next="x" * (MAX_NEXT + 1))


def test_a_next_when_without_a_next_fails():
    with pytest.raises(ValueError, match="next_when"):
        Text("Short.", next_when="started")


def test_apply_adds_next_and_next_when_only_to_the_rows_that_have_them(monkeypatch):
    monkeypatch.setattr(
        texts,
        "TEXTS",
        {"a": Text("Short.", next="b follows."), "b": Text("Short.", next="c follows.", next_when="started"), "c": Text("Short.")},
    )

    a, b, c = texts.apply([tool("a"), tool("b"), tool("c")])

    assert a["next"] == "b follows." and "nextWhen" not in a
    assert b["next"] == "c follows." and b["nextWhen"] == "started"
    assert "next" not in c and "nextWhen" not in c


def test_the_content_tools_and_the_script_guide_have_a_row():
    assert set(TEXTS) >= set(CONTENT_TOOLS) - set(NATIVE_OMITTED_TOOLS) | {"script_guide"}


def test_every_tool_the_editor_serves_has_a_row():
    assert set(TEXTS) == set(APP_TOOLS)


def test_no_short_text_sends_the_model_to_a_file_of_the_repository():
    """The exported text is not the docstring that test_guide.py reads, so it is checked here."""
    for name, text in TEXTS.items():
        for part in (text.description, *text.arguments.values()):
            assert not REPOSITORY_REFERENCE.search(part), f"{name}: {part}"


def test_every_call_a_short_text_writes_is_a_served_tool():
    for name, text in TEXTS.items():
        for part in (text.description, *text.arguments.values()):
            assert set(CALL.findall(part)) <= set(APP_TOOLS), f"{name}: {part}"


def sections(topic: str) -> list[str]:
    return re.findall(r"^## (\w+)$", bagi_guide.read(topic, bagi_guide.NATIVE), re.MULTILINE)


def test_every_tool_with_a_row_but_the_guide_and_howto_has_a_section_of_the_topic_tools():
    assert set(TEXTS) - {"guide", "howto"} <= set(sections("tools"))
    assert not {"guide", "howto"} & set(sections("tools"))


def test_the_topic_tools_has_one_section_per_tool():
    found = sections("tools")
    assert len(found) == len(set(found))
