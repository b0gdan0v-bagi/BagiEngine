"""The guide both MCP servers serve (bagi_guide.py and guide/): a model that reads it has no file of the repository, so a text may only name what
that model can call or read."""

import asyncio
import os
import re
import sys
from pathlib import Path

import pytest

import bagi_guide
from bagi_control_client import ControlError
from bagi_guide import APP, EDITOR, LOCAL, NATIVE, GuideError
from bagi_hints import HINTS, LOCAL_ONLY, NATIVE_HINTS, NATIVE_ONLY, PLAYING_ONLY, explain, hints_for
from fake_control_server import FakeControlServer, FakeError

TOOL_DIR = Path(__file__).resolve().parents[1]

PROFILES = (LOCAL, APP, EDITOR, NATIVE)
# A call written in a text; a method of an object (`ui.SetVar`, `self:on`) is not one
CALL = re.compile(r"(?<![\w.:])([a-z][a-z0-9_]*)\(")
# A snake_case name in backticks or called; Luau's own names have no underscore or follow an object
TOOL_NAME = re.compile(r"(?:`|(?<![\w.:]))([a-z][a-z0-9]*(?:_[a-z0-9]+)+)(?=`|\()")
# A tool the text says not every server has
QUALIFIED = re.compile(r"the tool `\w+` where there is one")
# The topics that write Luau calls with no object, which are no tools: the hooks of a script, a handler, a builtin
LUAU_TOPICS = ("scripts",)
LUAU_NAMES = {"start", "update", "stop", "save", "restore", "handler", "print", "warn", "assert", "tonumber"}
REPOSITORY_REFERENCE = re.compile(r"\.claude|CLAUDE\.md|AGENTS\.md|README|\.md\b|\bdocs/|\bskill", re.IGNORECASE)


def texts(profile: str) -> dict[str, str]:
    return {topic: bagi_guide.read(topic, profile) for topic in bagi_guide.topics(profile)}


def instructions() -> dict[str, str]:
    pytest.importorskip("mcp")
    import bagi_mcp_profiles
    import bagi_mcp

    return {
        "local": bagi_mcp.INSTRUCTIONS,
        "app": bagi_mcp_profiles.APP_INSTRUCTIONS,
        "remote": bagi_mcp_profiles.REMOTE_INSTRUCTIONS,
    }


@pytest.mark.parametrize("profile", PROFILES)
def test_every_topic_loads_and_its_includes_resolve(profile):
    for topic, text in texts(profile).items():
        assert text.startswith("# "), topic
        assert "<!-- include" not in text and "not part of this installation" not in text, topic


def test_an_included_file_is_the_one_the_engine_runs_without_its_comments():
    text = bagi_guide.read("bindings", EDITOR)

    assert 'call="app.ShowScene"' in text and '<machine id="tweens"' in text
    assert "<!--" not in text and "<?xml" not in text


def test_every_file_of_the_guide_belongs_to_a_topic():
    included = set(bagi_guide._INCLUDE.findall("\n".join(path.read_text(encoding="utf-8") for path in bagi_guide.GUIDE_DIR.glob("*.md"))))
    for path in bagi_guide.GUIDE_DIR.iterdir():
        if path.suffix != ".md":
            assert path.relative_to(bagi_guide.ENGINE_ROOT).as_posix() in included, path.name
            continue
        topic, *profile = path.name.removesuffix(".md").split(".")
        assert topic in bagi_guide.TOPICS and (not profile or profile[0] in PROFILES), path.name


def test_every_call_a_topic_writes_is_a_tool_of_every_server_that_serves_it():
    pytest.importorskip("mcp")
    import bagi_mcp_profiles
    import bagi_mcp

    servers = {
        "local": (LOCAL, {tool.name for tool in bagi_mcp.server._tool_manager.list_tools()}),  # no public list outside the async protocol
        "app": (bagi_mcp_profiles.APP.guide, set(bagi_mcp_profiles.APP.tools)),
        "remote": (bagi_mcp_profiles.REMOTE.guide, set(bagi_mcp_profiles.REMOTE.tools)),
    }
    for server, (profile, tools) in servers.items():
        for topic, text in texts(profile).items():
            calls = set(CALL.findall(text)) - (LUAU_NAMES if topic in LUAU_TOPICS else set())
            assert calls <= tools, f"{topic} on the {server} server: {sorted(calls - tools)}"


def test_every_tool_the_scripts_topic_names_is_a_tool_of_every_server_that_serves_it():
    pytest.importorskip("mcp")
    import bagi_mcp_profiles
    import bagi_mcp

    servers = {
        "local": (LOCAL, {tool.name for tool in bagi_mcp.server._tool_manager.list_tools()}),
        "app": (bagi_mcp_profiles.APP.guide, set(bagi_mcp_profiles.APP.tools)),
    }
    not_tools = set(script_status_names()) | HINTS.keys()
    for server, (profile, tools) in servers.items():
        named = set(TOOL_NAME.findall(QUALIFIED.sub("", bagi_guide.read("scripts", profile)))) - not_tools
        assert "script_write" in named, "the names were not found: the test needs an update"
        assert named <= tools, f"scripts on the {server} server: {sorted(named - tools)}"


def test_no_topic_and_no_instruction_sends_the_model_to_a_file_of_the_repository():
    everything = {f"{profile} {topic}": text for profile in PROFILES for topic, text in texts(profile).items()}
    for name, text in (everything | instructions()).items():
        assert not REPOSITORY_REFERENCE.search(text), f"{name}: {REPOSITORY_REFERENCE.search(text)[0]}"


def test_every_server_says_to_call_the_guide_first():
    for name, text in instructions().items():
        assert "Call guide() first" in text, name


@pytest.mark.parametrize("profile,served", [("APP", True), ("REMOTE", False)])
def test_the_scripts_topic_is_served_where_the_script_tools_are(profile, served):
    mcp = pytest.importorskip("mcp")
    import bagi_mcp_profiles
    import bagi_mcp

    session = bagi_mcp.session
    server = bagi_mcp_profiles.build_server(getattr(bagi_mcp_profiles, profile), lambda: None)  # the guide reads no editor

    async def run():
        async with mcp.Client(server) as client:
            return await client.call_tool("guide", {"topic": "scripts"})

    try:
        answer = asyncio.run(run())
    finally:
        bagi_mcp.session = session
    assert answer.is_error is not served, answer.content
    assert ("# Scripts of this engine" in answer.content[0].text) is served


def test_the_start_topic_lists_the_topics_its_server_has():
    local, editor = bagi_guide.read("start", LOCAL), bagi_guide.read("start", EDITOR)

    assert "- `testing`:" in local and "- `testing`:" not in editor
    assert "- `content`:" in local and "- `content`:" in editor
    assert "## Built on this machine" in local and "## Built on this machine" not in editor


@pytest.mark.parametrize("topic", ["nothing", "../start", "start.local", ""])
def test_an_unknown_topic_is_refused_with_the_list_of_topics(topic):
    with pytest.raises(GuideError, match="content, bindings"):
        bagi_guide.read(topic, EDITOR)


@pytest.mark.parametrize("profile", PROFILES)
def test_every_server_says_what_the_format_of_a_project_is(profile):
    text = bagi_guide.read("format", profile)

    assert "`startScene`" in text and "`contentVersion`" in text and ".bagi-backup/" in text and "update the editor" in text


@pytest.mark.parametrize("profile", PROFILES)
def test_the_format_names_the_new_game_menu_only_with_the_command_check(profile):
    text = bagi_guide.read("format", profile)

    assert "File, New app" in text and "demo's" in text and "https://engine.bagiz.dev/editor-macos/" in text
    # only the editor's own server has the tool editor_commands to name
    assert ('editor_commands(id="project.new")' in text and "`available`" in text) == (profile == NATIVE)


def test_the_limits_of_the_native_server_say_the_demo_editor_has_no_projects():
    text = bagi_guide.read("limits", NATIVE)

    assert "no projects at all" in text and "plain BagiEngine editor" in text and "https://engine.bagiz.dev/editor-macos/" in text


def test_a_topic_of_the_local_server_alone_is_unknown_to_the_editor():
    assert bagi_guide.read("testing", LOCAL)
    with pytest.raises(GuideError):
        bagi_guide.read("testing", EDITOR)


def program(path: Path) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"")
    path.chmod(0o755)


def test_the_built_apps_are_the_programs_of_each_preset_without_tests_and_engine_tools(tmp_path):
    suffix = ".exe" if sys.platform == "win32" else ""
    for name in ("Chess", "ChessTests", "BagiRoomServer"):
        program(tmp_path / "build" / "fast" / "bin" / f"{name}{suffix}")
    program(tmp_path / "build" / "multi" / "bin" / "Debug" / f"Chess{suffix}")
    (tmp_path / "build" / "fast" / "bin" / "libvulkan.dylib").write_bytes(b"")

    assert bagi_guide.built_apps(tmp_path) == {"fast": ["Chess"], "multi": ["Chess"]}


def test_with_nothing_built_the_start_topic_says_what_to_build(monkeypatch, tmp_path):
    monkeypatch.setattr(bagi_guide, "ENGINE_ROOT", tmp_path)

    text = bagi_guide.read("start", LOCAL)

    assert "No app is built" in text and "cmake --build --preset" in text and os.fspath(tmp_path) in text


def test_the_guide_needs_no_game_over_stdio():
    mcp = pytest.importorskip("mcp")

    async def run() -> None:
        parameters = mcp.StdioServerParameters(command=sys.executable, args=[str(TOOL_DIR / "bagi_mcp.py")])
        async with mcp.Client(parameters) as client:
            start = await client.call_tool("guide", {})
            assert not start.is_error and "## Topics" in start.content[0].text
            testing = await client.call_tool("guide", {"topic": "testing"})
            assert not testing.is_error and "ui_click" in testing.content[0].text
            unknown = await client.call_tool("guide", {"topic": "nothing"})
            assert unknown.is_error and "content, bindings" in unknown.content[0].text

    asyncio.run(run())


# Codes a docstring names that need no sentence: the message says all there is to do
SELF_EXPLANATORY = {"invalid_params", "too_long", "unsupported", "not_recording"}
# A code is a snake_case word, and these that have no underscore
CODE = re.compile(r"\b(?:[a-z]+(?:_[a-z]+)+|interning|hidden|unsupported)\b")


def servers() -> dict:
    """The tools each server lists, by the name of its profile."""
    import bagi_mcp_profiles
    import bagi_mcp

    built = {
        "local": bagi_mcp.server,
        "app": bagi_mcp_profiles.build_server(bagi_mcp_profiles.APP, lambda: None),
        "remote": bagi_mcp_profiles.build_server(bagi_mcp_profiles.REMOTE, lambda: None),
    }
    return {name: {tool.name: tool for tool in asyncio.run(server.list_tools())} for name, server in built.items()}


@pytest.fixture(name="served")
def served_tools(monkeypatch):
    pytest.importorskip("mcp")
    import bagi_mcp

    monkeypatch.setattr(bagi_mcp, "session", bagi_mcp.session)  # build_server rebinds it
    return servers()


def test_no_served_description_sends_the_model_to_a_file_of_the_repository(served):
    for server, tools in served.items():
        for name, tool in tools.items():
            found = REPOSITORY_REFERENCE.search(tool.description or "")
            assert not found, f"{name} on the {server} server: {found[0]}"


def test_every_code_a_description_lists_has_a_hint_or_is_self_explanatory(served):
    tools = served["local"]
    listed = {}
    for name, tool in tools.items():
        for errors in re.findall(r"Errors:(.*?)(?:\n\s*\n|\Z)", tool.description or "", re.DOTALL):
            listed.update({code: name for code in CODE.findall(errors) if code not in tools})

    assert "node_not_found" in listed, "the lists were not found: the test needs an update"
    assert {code: name for code, name in listed.items() if code not in HINTS and code not in SELF_EXPLANATORY} == {}
    assert not SELF_EXPLANATORY & HINTS.keys()


def test_a_hint_names_a_tool_the_other_servers_lack_only_with_where_it_exists(served):
    everywhere = set.intersection(*(set(tools) for tools in served.values()))
    local_only = set(served["local"]) - everywhere
    native_only = set(served["app"]) - set().union(*(set(tools) for name, tools in served.items() if name != "app"))
    assert {"editor_commands", "editor_command", "editor_panels", "editor_panel_set"} <= native_only
    # A tool that some server lacks, such as the Viewport's picture that the local and the remote server do not have, needs a qualifier too
    missing_somewhere = set().union(*(set(tools) for tools in served.values())) - everywhere
    for code, hint in HINTS.items():
        words = set(re.findall(r"[a-z_]+", hint))
        assert not local_only & words or LOCAL_ONLY in hint, f"{code}: {sorted(local_only & words)}"
        assert not native_only & words or NATIVE_ONLY in hint, f"{code}: {sorted(native_only & words)}"
        assert not missing_somewhere & words or LOCAL_ONLY in hint or NATIVE_ONLY in hint, f"{code}: {sorted(missing_somewhere & words)}"


def test_the_hints_of_the_command_table_say_what_to_do():
    for code in ("unknown_command", "command_denied", "command_unavailable", "panel_closed"):
        assert code in HINTS and len(HINTS[code]) > 40, code
    assert "open the panel" in HINTS["panel_closed"]
    assert explain(ControlError("panel_closed", "the panel is closed")).splitlines()[1] == HINTS["panel_closed"]


def test_the_errors_of_the_editors_own_tools_have_a_hint_and_none_sends_its_model_to_launch_app(served):
    tools = served["app"]
    parameters = {name for tool in tools.values() for name in tool.input_schema.get("properties", {})}
    for name in ("play", "stop", "screenshot", "editor_command"):
        for code in CODE.findall(tools[name].description or ""):
            if code not in tools and code not in parameters:
                assert code in HINTS or code in SELF_EXPLANATORY, f"{name}: {code}"
    for code in ("not_editor", "no_active_app"):
        assert "launch_app" not in HINTS[code] or LOCAL_ONLY in HINTS[code], code


def test_the_errors_topic_is_the_table_of_hints_of_its_server():
    for profile in (LOCAL, APP, EDITOR, NATIVE):
        text = bagi_guide.read("errors", profile)
        assert all(f"- `{code}`: {hint}" in text for code, hint in hints_for(profile == NATIVE).items()), profile
    assert "launch_app" in bagi_guide.read("errors", EDITOR)
    assert "launch_app" not in bagi_guide.read("errors", NATIVE)


def test_the_native_hints_are_the_shared_codes_and_name_no_tool_the_native_server_lacks(served):
    others = set().union(*(set(tools) for name, tools in served.items() if name != "app"))
    lacking = others - set(served["app"])
    assert {"launch_app", "edit_begin", "reset", "schema", "list_actions"} <= lacking

    assert NATIVE_HINTS.keys() <= HINTS.keys()
    assert hints_for(False) is HINTS and hints_for(True).keys() == HINTS.keys()
    for code, hint in hints_for(True).items():
        assert not lacking & set(re.findall(r"[A-Za-z_]+", hint)), f"{code}: {sorted(lacking & set(re.findall(r'[A-Za-z_]+', hint)))}"
        assert LOCAL_ONLY not in hint and NATIVE_ONLY not in hint and PLAYING_ONLY not in hint, code


def test_a_native_hint_replaces_every_shared_one_that_the_local_server_alone_serves():
    shared = {code for code, hint in HINTS.items() if LOCAL_ONLY in hint and PLAYING_ONLY not in hint}

    assert shared <= NATIVE_HINTS.keys(), sorted(shared - NATIVE_HINTS.keys())
    assert all(hints_for(True)[code] == HINTS[code].replace(f" ({PLAYING_ONLY})", "").replace(f" ({NATIVE_ONLY})", "") for code in HINTS.keys() - NATIVE_HINTS.keys())


# Script codes whose message says all there is to do
SELF_EXPLANATORY_SCRIPT_CODES = {"too_long", "no_visitor", "not_fixed", "too_many_paths", "script_error"}


def script_status_names() -> list[str]:
    header = (bagi_guide.ENGINE_ROOT / "src/Modules/BECore/Scripting/ScriptValue.h").read_text(encoding="utf-8")
    names = re.search(r"CORE_ENUM\(ScriptStatus, \w+,([^)]*)\)", header)
    assert names, "the enum was not found: the test needs an update"
    return [name.strip() for name in names[1].split(",")]


def test_every_code_a_script_can_be_refused_with_has_a_hint_or_is_self_explanatory():
    names = script_status_names()

    assert "stale_handle" in names
    assert [name for name in names if name not in HINTS and name not in SELF_EXPLANATORY_SCRIPT_CODES] == []
    assert SELF_EXPLANATORY_SCRIPT_CODES <= set(names) - HINTS.keys()


def test_a_refusal_without_a_hint_is_its_message_alone():
    assert explain(ControlError("invalid_params", "'x' is missing")) == "invalid_params: 'x' is missing"
    assert explain(ValueError("no code")) == "no code"


def test_a_refused_call_over_stdio_keeps_the_code_line_and_says_what_to_do():
    mcp = pytest.importorskip("mcp")

    def game(method: str, params: dict | None):
        if method == "scene_get":
            raise FakeError("node_not_found", "no node at 'Nothing'")
        return {"apps": []} if method == "list_apps" else {}

    fake = FakeControlServer(game)
    port = fake.start()

    async def run() -> None:
        parameters = mcp.StdioServerParameters(command=sys.executable, args=[str(TOOL_DIR / "bagi_mcp.py")])
        async with mcp.Client(parameters) as client:
            assert not (await client.call_tool("connect", {"port": port})).is_error
            refused = await client.call_tool("scene_get", {"node": "Nothing", "component": "C"})
            lines = refused.content[0].text.splitlines()
            assert refused.is_error and lines[0].endswith("node_not_found: no node at 'Nothing'"), lines
            assert lines[1:] == [HINTS["node_not_found"]]

    try:
        asyncio.run(run())
    finally:
        fake.stop()


def test_the_native_profile_serves_the_commands_topic_and_no_other_profile_does():
    assert "commands" in bagi_guide.topics(NATIVE)
    for profile in (LOCAL, APP, EDITOR):
        assert "commands" not in bagi_guide.topics(profile), profile
    assert "- `commands`:" in bagi_guide.read("start", NATIVE)
    assert "- `commands`:" not in bagi_guide.read("start", APP)
    for name in ("editor_commands", "editor_command", "panel_closed", "play", "step", "stop", "log_mark", "log_since", "screenshot"):
        assert name in bagi_guide.read("commands", NATIVE), name
    with pytest.raises(GuideError):
        bagi_guide.read("commands", APP)


def test_the_commands_topic_is_short():
    assert len(bagi_guide.read("commands", NATIVE).encode()) <= 2800


def test_the_commands_topic_tells_the_long_rows_and_where_the_context_is():
    text = bagi_guide.read("commands", NATIVE)
    for word in ("started", "watch", "editor_selection", "viewport_screenshot", "log_since", "log_mark", "editor_state", "editor_panels", "status"):
        assert word in text, word
    assert 'level="error"' in text


def test_the_instructions_of_the_editor_server_name_the_long_rows_and_the_context():
    pytest.importorskip("mcp")
    import bagi_mcp_profiles

    # The tool text is always in the agent's context; McpBudgetTest holds the byte budget of the committed table.
    for text in (bagi_mcp_profiles.APP_INSTRUCTIONS,):
        assert "job_status" in text and "wait" in text and 'log_since(0, "error")' in text


def test_the_native_profile_serves_the_panels_topic_and_no_other_profile_does():
    assert "panels" in bagi_guide.topics(NATIVE)
    for profile in (LOCAL, APP, EDITOR):
        assert "panels" not in bagi_guide.topics(profile), profile
    assert "- `panels`:" in bagi_guide.read("start", NATIVE)
    text = bagi_guide.read("panels", NATIVE)
    for name in ("editor_panels", "editor_panel_set", "editor_command", "panel_closed", "control_disabled", "version", "since"):
        assert name in text, name
    assert "topic `panels`" in bagi_guide.read("commands", NATIVE)
    with pytest.raises(GuideError):
        bagi_guide.read("panels", APP)


@pytest.mark.parametrize("profile", PROFILES)
def test_the_content_topics_of_animation_particles_and_audio_are_served_by_every_server(profile):
    topics = bagi_guide.topics(profile)

    assert {"animation", "particles", "audio"} <= set(topics)
    for topic in ("commands", "panels"):
        assert (topic in topics) == (profile == NATIVE), (topic, profile)
    assert "- `audio`:" in bagi_guide.read("start", profile)


def test_only_the_native_ending_of_the_animation_topic_tells_how_to_watch_a_clip():
    assert "play()" in bagi_guide.read("animation", NATIVE)
    for profile in (LOCAL, APP, EDITOR):
        assert "play()" not in bagi_guide.read("animation", profile), profile


def test_the_native_recipes_of_the_new_topics_have_the_words_the_entry_needs():
    keywords = {topic: {word for item in bagi_guide.recipes(NATIVE) if item.topic == topic for word in item.keywords} for topic in ("animation", "particles", "audio")}

    assert {"track", "loop"} <= keywords["animation"]
    assert {"burst", "click"} <= keywords["particles"]
    assert "sound" in keywords["audio"]


def test_a_recipe_is_read_by_its_slug_or_by_its_title_in_any_case():
    item = next(item for item in bagi_guide.recipes(NATIVE) if item.topic == "scripts" and " " in item.title)

    by_slug = bagi_guide.read("scripts", NATIVE, item.recipe)

    assert bagi_guide.read("scripts", NATIVE, item.title.upper()) == by_slug
    with pytest.raises(bagi_guide.GuideError, match=item.recipe):
        bagi_guide.read("scripts", NATIVE, "no such title")
    with pytest.raises(bagi_guide.GuideError):
        bagi_guide.read("tools", NATIVE, item.title)


def test_limits_and_calls_are_served_by_the_native_profile_alone():
    for topic in ("limits", "calls"):
        assert topic in bagi_guide.topics(NATIVE)
        assert f"- `{topic}`:" in bagi_guide.read("start", NATIVE)
        for profile in (LOCAL, APP, EDITOR):
            assert topic not in bagi_guide.topics(profile), (topic, profile)
            with pytest.raises(GuideError):
                bagi_guide.read(topic, profile)


@pytest.mark.parametrize("profile", PROFILES)
def test_the_topic_list_of_start_holds_start_itself(profile):
    assert "- `start`:" in bagi_guide.read("start", profile)


def test_the_calls_topic_tells_the_three_classes_and_follows_long_work_with_a_bounded_wait():
    text = bagi_guide.read("calls", NATIVE)

    for word in ("started", "job_status", "wait=30", "step", "scene_*"):
        assert word in text, word
    assert "never loop" in text.lower()


def test_the_native_start_tells_how_to_tell_the_kind_of_game():
    text = bagi_guide.read("start", NATIVE)

    assert "appType" in text and "ProjectGame" in text and "C++ app" in text
    assert "appType" in bagi_guide.read("tools", NATIVE)


def test_the_colour_example_and_the_empty_selection_are_in_the_tools_and_content_topics():
    tools, content = bagi_guide.read("tools", NATIVE), bagi_guide.read("content", EDITOR)

    assert "color.r" in tools and "color.r" in content and '"r": 200' in content
    assert "scene_tree" in tools.split("## editor_selection", 1)[1].split("##", 1)[0]


def test_the_bindings_topic_says_who_sets_a_text_variable_and_for_which_game():
    text = bagi_guide.read("bindings", EDITOR)

    assert "{score}" in text and "C++ app" in text and "data-only app" in text and "ProjectGame" in text


def test_the_hints_of_the_panel_tools_say_what_to_do():
    for code in ("unknown_panel", "panel_denied", "unknown_binding", "control_disabled", "control_hidden", "bad_value"):
        assert code in HINTS and len(HINTS[code]) > 40, code
    assert "do not look for another way" in HINTS["panel_denied"]


def test_the_native_server_says_it_can_play_where_the_gateway_and_the_chat_say_they_cannot():
    claim = "no tool here starts, stops or plays it"
    assert claim in bagi_guide.read("start", EDITOR) and claim in bagi_guide.read("start", APP)
    assert claim not in bagi_guide.read("start", NATIVE)
    press = "ask the person to press Play"
    assert press in bagi_guide.read("scripts", APP)
    assert press not in bagi_guide.read("scripts", NATIVE)
    assert "`play()`" in bagi_guide.read("scripts", NATIVE)
    for topic in bagi_guide.topics(NATIVE):
        assert press not in bagi_guide.read(topic, NATIVE), topic


def test_the_native_scripts_ending_keeps_the_first_three_steps_of_the_chats():
    def steps(profile: str) -> str:
        text = bagi_guide.read("scripts", profile)
        return text[text.index("## Working on a script") : text.index("\n4. ")]

    assert steps(NATIVE) == steps(APP)


def test_the_other_profiles_read_every_ending_they_read_before():
    assert "scene_tree() shows the active scene" in bagi_guide.read("start", EDITOR)
    assert "undo() takes a change back" in bagi_guide.read("content", APP) and "undo() takes a change back" in bagi_guide.read("content", NATIVE)


def test_not_editable_hint_no_longer_sends_bindings_to_a_file():
    hint = HINTS["not_editable"]
    assert "written as a file" not in hint
    assert "No tool writes rules" not in bagi_guide.read("bindings", EDITOR)


def test_not_editable_hint_no_longer_promises_a_file_for_text_strings_and_the_manifest():
    hint = HINTS["not_editable"]
    assert "project.xml" not in hint and "string table" not in hint
    assert "take doc_set only" not in hint and "a material has no list" in hint


def test_the_guide_names_the_documents_of_strings_fonts_and_the_manifest():
    content = bagi_guide.read("content", EDITOR)
    for name in ("config:UIStrings", "config:TextConfig", "config:project"):
        assert name in content
    assert "languages[0].strings[3].text" in content and "families[1].faces" in content
    assert "config:project" in bagi_guide.read("format", EDITOR)
    assert "No manifest" not in bagi_guide.read("limits", NATIVE)
