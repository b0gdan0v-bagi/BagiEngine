"""agentchat_summary: the one-line texts of a tool row."""

from agentchat_summary import ELLIPSIS, MAX_SUMMARY_CHARS, summarize_input, summarize_result, tool_label


def test_our_tools_lose_the_server_prefix_and_others_keep_their_name():
    assert tool_label("mcp__bagi__scene_tree") == "scene_tree"
    assert tool_label("mcp__other__thing") == "mcp__other__thing"
    assert tool_label("Bash") == "Bash"


def test_an_input_is_compact_json_on_one_line():
    assert summarize_input({"path": "Scene/A", "value": [1, 2]}) == '{"path":"Scene/A","value":[1,2]}'
    assert summarize_input({"text": "a\nb"}) == '{"text":"a\\nb"}', "a newline of a value is escaped by JSON, never a line break"


def test_no_input_is_no_summary():
    assert summarize_input(None) is None and summarize_input({}) is None


def test_a_long_input_is_cut_with_an_ellipsis_to_the_limit():
    text = summarize_input({"v": "x" * 1000})
    assert len(text) == MAX_SUMMARY_CHARS and text.endswith(ELLIPSIS)


def test_a_result_string_collapses_its_whitespace():
    assert summarize_result("a\n  b\t\tc") == "a b c"


def test_a_result_of_blocks_joins_their_text_and_skips_the_rest():
    content = [{"type": "text", "text": "one"}, {"type": "resource", "data": "..."}, {"type": "text", "text": "two\nlines"}]
    assert summarize_result(content) == "one two lines"


def test_a_picture_in_a_result_is_a_mark_and_its_data_never_reaches_the_row():
    data = "iVBORw0KGgo" * 50
    blocks = [{"type": "text", "text": "{}"}, {"type": "image", "data": data, "mimeType": "image/png"}, {"type": "image", "source": {"type": "base64", "data": data}}]

    assert summarize_result(blocks) == "{} [image] [image]"
    assert summarize_result({"type": "image", "data": data}) == "[image]"
    assert summarize_result([object(), 5, {"type": "text", "text": 7}]) is None


def test_a_result_without_text_is_no_summary():
    assert summarize_result(None) is None and summarize_result("  \n") is None and summarize_result([]) is None


def test_a_long_result_is_cut_and_has_no_newline():
    text = summarize_result(["y" * 500])
    assert len(text) == MAX_SUMMARY_CHARS and "\n" not in text
