"""The guide topic `blender` of the editor's own server: how a model of the person's open Blender gets into the game."""

import json
import re

import pytest

import bagi_guide
from bagi_guide import APP, EDITOR, LOCAL, NATIVE, GuideError
from test_guide import CALL, REPOSITORY_REFERENCE

SLUGS = ["find-the-model", "export-from-blender", "import-and-place", "publish-a-linked-model"]
EXPORT_SETTINGS = bagi_guide.ENGINE_ROOT / "tools" / "artgen" / "model3d" / "export_settings.json"
EDITOR_JSON = bagi_guide.ENGINE_ROOT / "assets" / "mcp" / "editor.json"


def blender_recipes() -> dict[str, str]:
    return {item.recipe: item.text for item in bagi_guide.recipes(NATIVE) if item.topic == "blender"}


def test_the_topic_is_served_by_the_editors_own_server_alone():
    assert "blender" in bagi_guide.topics(NATIVE)
    for profile in (LOCAL, APP, EDITOR):
        assert "blender" not in bagi_guide.topics(profile)
        with pytest.raises(GuideError):
            bagi_guide.read("blender", profile)


def test_the_topic_list_of_start_names_it_and_start_points_to_it():
    assert "`blender`" in bagi_guide.read("start", NATIVE)
    assert "topic `blender`" in bagi_guide.read("start", NATIVE, "this-session")


def test_the_topic_has_its_recipes_in_order():
    assert list(blender_recipes()) == SLUGS


def test_the_open_scene_comes_before_the_game_and_the_libraries_wait_for_the_person():
    text = blender_recipes()["find-the-model"]

    assert text.index("get_scene_info") < text.index("asset_list") < text.index("search_assets")
    assert "Only on the person's word" in text and "never start one" in text.lower()
    assert "generate_3d" in text and "not through the Blender server's generate_3d" in text


def test_the_export_recipe_holds_the_one_copy_of_the_settings_file():
    block = re.search(r"```json\n(.*?)\n```", blender_recipes()["export-from-blender"], re.DOTALL)

    assert block and json.loads(block[1]) == json.loads(EXPORT_SETTINGS.read_text(encoding="utf-8"))


def test_the_text_names_no_tool_the_server_lacks_and_no_repository_file():
    pytest.importorskip("mcp")
    import bagi_mcp_profiles

    tools = set(bagi_mcp_profiles.APP.tools)
    for slug, text in blender_recipes().items():
        assert not REPOSITORY_REFERENCE.search(text), slug
        assert set(CALL.findall(text)) <= tools, f"{slug}: {sorted(set(CALL.findall(text)) - tools)}"
    assert "tools/" not in "\n".join(blender_recipes().values())


def test_the_committed_table_holds_the_recipes():
    content = json.loads(EDITOR_JSON.read_text(encoding="utf-8"))

    assert [item["recipe"] for item in content["recipes"] if item["topic"] == "blender"] == SLUGS


def test_howto_finds_the_recipes_by_what_the_person_says():
    found = bagi_guide.howto(NATIVE, "put the mushroom from my open blender on the scene")
    exported = bagi_guide.howto(NATIVE, "export a model from blender as glb")

    assert "blender/find-the-model" in [f"{hit['topic']}/{hit['recipe']}" for hit in found["hits"][:2]]
    assert (exported["hits"][0]["topic"], exported["hits"][0]["recipe"]) == ("blender", "export-from-blender")
