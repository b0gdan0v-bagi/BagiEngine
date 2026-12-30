"""The recipes of the guide (bagi_guide.py): the sections of a topic, their keyword lines and the howto search over them."""

import json

import pytest

import bagi_guide
import bagi_hints
import export_mcp
from bagi_guide import EDITOR, GuideError, Topic

ALPHA = """# Alpha

Text before the first section is no recipe.

## Node paths
<!-- keywords: path, address -->

A path names a node.

```
## not a heading
```

## Undo
<!-- keywords: history, revert -->
Undo steps back one edit.

## Undo

The second one of the name.

## Plain
Has no keyword line.
"""

BETA = """# Beta

## scene_set
<!-- keywords: field, value, write -->
Sets the value of a field of a node.
"""


@pytest.fixture
def guide(tmp_path, monkeypatch):
    def make(**files):
        for name, text in files.items():
            (tmp_path / f"{name}.md").write_text(text, encoding="utf-8")
        monkeypatch.setattr(bagi_guide, "GUIDE_DIR", tmp_path)
        monkeypatch.setattr(bagi_guide, "TOPICS", {name: Topic(name) for name in files})

    make(alpha=ALPHA, beta=BETA)
    return make


def test_a_section_is_a_recipe_with_a_slug_and_the_keywords_of_its_line(guide):
    found = bagi_guide.recipes(EDITOR)

    assert [(item.topic, item.recipe) for item in found] == [
        ("alpha", "node-paths"),
        ("alpha", "undo"),
        ("alpha", "undo-2"),
        ("alpha", "plain"),
        ("beta", "scene_set"),
    ]
    paths = found[0]
    assert paths.title == "Node paths" and paths.keywords == ("path", "address")
    assert found[3].keywords == ()


def test_a_heading_inside_a_code_fence_is_no_heading(guide):
    paths = bagi_guide.recipes(EDITOR)[0]

    assert "## not a heading" in paths.text
    assert paths.text == "## Node paths\n\nA path names a node.\n\n```\n## not a heading\n```"


def test_the_keyword_line_is_in_no_text_that_is_served(guide):
    whole = bagi_guide.read("alpha", EDITOR)

    assert "keywords:" not in whole
    assert "## Undo\nUndo steps back one edit." in whole
    assert bagi_guide.read("alpha", EDITOR, "undo") == "## Undo\nUndo steps back one edit.\n"
    assert all("keywords:" not in item.text for item in bagi_guide.recipes(EDITOR))


def test_an_unknown_recipe_lists_the_recipes_of_the_topic(guide):
    with pytest.raises(GuideError, match=r"'beta' has no recipe 'nope'.*scene_set"):
        bagi_guide.read("beta", EDITOR, "nope")


def test_the_generated_topic_list_of_start_is_a_recipe_of_its_own(monkeypatch):
    found = [item for item in bagi_guide.recipes(bagi_guide.NATIVE) if item.topic == "start" and item.recipe == "topics"]

    assert len(found) == 1 and "guide" in found[0].keywords and found[0].text.startswith("## Topics\nRead one with guide(topic):")


def test_the_best_match_of_each_word_scores_and_a_tie_keeps_the_table_order(guide):
    # "undo": title 3 in both recipes of alpha; "value" is a keyword (2) of scene_set; "field" is in its text and keyword
    answer = bagi_guide.howto(EDITOR, "undo")
    assert [hit["recipe"] for hit in answer["hits"]] == ["undo", "undo-2"]
    assert answer["total"] == 2

    answer = bagi_guide.howto(EDITOR, "node")
    # title (3) of node-paths, text (1) of scene_set, the text of node-paths counts once
    assert [hit["recipe"] for hit in answer["hits"]] == ["node-paths", "scene_set"]

    answer = bagi_guide.howto(EDITOR, "scene field")
    assert answer["hits"][0]["recipe"] == "scene_set"


def test_a_word_in_a_title_and_in_the_text_scores_the_title_only(guide):
    guide(a="# A\n\n## Move\n<!-- keywords: x -->\nmove move move\n\n## Other\n<!-- keywords: move -->\ntext\n\n## Third\nmove\n")

    assert [hit["recipe"] for hit in bagi_guide.howto(EDITOR, "move")["hits"]] == ["move", "other", "third"]


def test_the_query_is_lower_cased_split_at_non_word_bytes_and_short_words_are_dropped(guide):
    assert bagi_guide.howto(EDITOR, "SCENE_SET!") == bagi_guide.howto(EDITOR, "scene_set")
    assert bagi_guide.howto(EDITOR, "an of undo")["total"] == 2
    assert bagi_guide.howto(EDITOR, "undo-undo, undo")["total"] == 2


def test_only_the_first_eight_distinct_words_count(guide):
    query = " ".join(["aaa", "bbb", "ccc", "ddd", "eee", "fff", "ggg", "hhh", "undo"])

    assert bagi_guide.howto(EDITOR, query)["hits"] == []
    assert bagi_guide.howto(EDITOR, "aaa " * 20 + "undo")["total"] == 2


def test_at_most_five_hits_are_answered_and_total_counts_all(guide):
    guide(many="# M\n\n" + "".join(f"## Item {number}\nitem\n\n" for number in range(8)))

    answer = bagi_guide.howto(EDITOR, "item")

    assert [hit["recipe"] for hit in answer["hits"]] == [f"item-{number}" for number in range(5)]
    assert answer["total"] == 8


def test_a_hit_says_where_to_read_it(guide):
    hit = bagi_guide.howto(EDITOR, "scene_set")["hits"][0]

    assert hit == {
        "topic": "beta",
        "recipe": "scene_set",
        "title": "scene_set",
        "snippet": "Sets the value of a field of a node.",
        "read": 'guide(topic="beta", recipe="scene_set")',
    }


def test_the_snippet_is_cut_at_a_character_boundary_of_160_bytes(guide):
    # 159 bytes of ASCII, then a two-byte character that would cross the limit
    guide(long="# L\n\n## Long\n\n" + "a" * 159 + "é" + "tail\n")

    snippet = bagi_guide.howto(EDITOR, "long")["hits"][0]["snippet"]

    assert snippet == "a" * 159


def test_nothing_found_is_no_error_and_names_the_topics(guide):
    answer = bagi_guide.howto(EDITOR, "zzzzz")

    assert answer["hits"] == [] and answer["total"] == 0
    assert answer["topics"] == ["alpha", "beta"] and "guide()" in answer["hint"]


@pytest.mark.parametrize("query", ["", "  ", "a to of", "!!", None, 7])
def test_a_query_without_a_word_is_refused(guide, query):
    with pytest.raises(GuideError, match="howto needs a query"):
        bagi_guide.howto(EDITOR, query)


# The bounds of a recipe of the editor's own server, which ctest BagiMcpExport checks through export_mcp.py
def _section(title: str, keywords: int, body: str = "Text.") -> str:
    return f"## {title}\n<!-- keywords: {', '.join(f'word{number}' for number in range(keywords))} -->\n{body}\n"


def _body_of(title: str, size: int) -> str:
    """A body that makes the recipe of `title` `size` bytes: two-byte letters, so that a count of characters would differ."""
    rest = size - len(f"## {title}\n".encode("utf-8"))
    return "é" * (rest // 2) + "a" * (rest % 2)


def test_a_recipe_on_the_bounds_has_no_fault(guide):
    fewest = _section("Fewest", bagi_guide.MIN_RECIPE_KEYWORDS)
    most = _section("Most", bagi_guide.MAX_RECIPE_KEYWORDS, _body_of("Most", bagi_guide.MAX_RECIPE_BYTES))
    guide(alpha=f"# A\n\n{fewest}\n{most}", beta=f"# B\n\n{fewest}")

    assert bagi_guide.recipe_faults() == []


@pytest.mark.parametrize("count", [bagi_guide.MIN_RECIPE_KEYWORDS - 1, bagi_guide.MAX_RECIPE_KEYWORDS + 1])
def test_a_keyword_count_outside_the_bounds_is_a_fault(guide, count):
    guide(alpha="# A\n\n" + _section("Odd", count), beta="# B\n\n" + _section("Fine", bagi_guide.MIN_RECIPE_KEYWORDS))

    [fault] = bagi_guide.recipe_faults()

    assert "alpha/odd" in fault and f"has {count} keywords" in fault
    assert f"{bagi_guide.MIN_RECIPE_KEYWORDS} to {bagi_guide.MAX_RECIPE_KEYWORDS}" in fault


def test_a_recipe_over_the_size_is_a_fault(guide):
    size = bagi_guide.MAX_RECIPE_BYTES + 1
    guide(alpha="# A\n\n" + _section("Long", bagi_guide.MIN_RECIPE_KEYWORDS, _body_of("Long", size)))

    [fault] = bagi_guide.recipe_faults()

    assert "alpha/long" in fault and f"is {size} bytes" in fault and str(bagi_guide.MAX_RECIPE_BYTES) in fault


def test_a_topic_without_a_recipe_is_a_fault(guide):
    guide(alpha="# A\n\n" + _section("Fine", bagi_guide.MIN_RECIPE_KEYWORDS), bare="# Bare\n\nNo section.\n")

    [fault] = bagi_guide.recipe_faults()

    assert "bare has no recipe" in fault


@pytest.mark.parametrize("arguments", [["--check"], []])
def test_the_export_refuses_a_broken_recipe_before_it_needs_mcp(guide, tmp_path, monkeypatch, capsys, arguments):
    guide(alpha="# A\n\n" + _section("Odd", bagi_guide.MAX_RECIPE_KEYWORDS + 1))
    monkeypatch.setattr(export_mcp, "build", lambda: pytest.fail("the table was built, which needs mcp"))
    monkeypatch.setattr(export_mcp, "OUTPUT", tmp_path / "editor.json")

    assert export_mcp.main(arguments) == export_mcp.EXIT_BAD_TEXT

    assert "refused: recipe alpha/odd" in capsys.readouterr().err
    assert not export_mcp.OUTPUT.exists()


# The real guide: what a model searches with has to be there for every recipe of the editor's own server
PROFILES = (bagi_guide.LOCAL, bagi_guide.APP, bagi_guide.EDITOR, bagi_guide.NATIVE)


def test_the_shipped_guide_is_within_the_bounds():
    assert bagi_guide.recipe_faults() == []


def test_the_recipe_slugs_of_a_topic_are_distinct_and_every_recipe_is_served():
    for profile in PROFILES:
        seen = set()
        for item in bagi_guide.recipes(profile):
            assert (item.topic, item.recipe) not in seen
            seen.add((item.topic, item.recipe))
            assert "keywords:" not in bagi_guide.read(item.topic, profile, item.recipe)
        for topic in bagi_guide.topics(profile):
            assert "keywords:" not in bagi_guide.read(topic, profile)


def test_the_groups_of_the_error_codes_hold_every_hint_once():
    grouped = [code for codes in bagi_hints.HINT_GROUPS.values() for code in codes]

    assert sorted(grouped) == sorted(bagi_hints.HINTS)


# What an agent types and the recipe a search has to put first. McpProtocolTest's HowtoFindsTheRecipesOfTheCommittedTable carries the same list for the C++
# answer: change both together
GOLDEN_QUERIES = (
    ("move a node under another", "tools", "scene_move_node"),
    ("undo", "tools", "undo"),
    ("set a field of a component", "tools", "scene_set"),
    ("press a button of a panel", "panels", "setting-a-field-and-pressing-a-button"),
    ("play the game and take a screenshot", "commands", "playing"),
    ("write a luau script", "tools", "script_write"),
    ("error code not_found", "errors", "codes-of-addresses"),
    ("bind a button to a scene", "bindings", "what-can-be-called"),
    ("3d camera axes", "scene3d", "3d-axes-units-and-the-camera"),
    ("light and shadow 3d", "scene3d", "3d-light-and-shadow"),
    ("turn the camera from a script", "scene3d", "turn-a-3d-camera-from-a-script"),
    ("collision sound", "content", "physics-hits-and-moving-a-body"),
    ("roll a ball", "scripts", "roll-a-ball"),
    ("copy an enemy", "scripts", "many-objects-of-one-kind"),
    ("missing link", "scripts", "a-component-that-knows-no-names"),
    ("third person hero", "scripts", "third-person-hero-the-walk"),
    ("camera stops at walls", "scripts", "third-person-hero-the-camera"),
    ("line of sight", "scripts", "3d-rays-sweeps-and-overlaps-from-a-script"),
    ("raycast from script", "scripts", "3d-rays-sweeps-and-overlaps-from-a-script"),
)


def test_the_golden_queries_find_their_recipe_first():
    for query, topic, recipe in GOLDEN_QUERIES:
        first = bagi_guide.howto(bagi_guide.NATIVE, query)["hits"][0]
        assert (first["topic"], first["recipe"]) == (topic, recipe), query


def test_the_committed_table_holds_the_recipes_the_golden_queries_name():
    committed = json.loads(export_mcp.OUTPUT.read_text(encoding="utf-8"))["recipes"]
    assert {(item["topic"], item["recipe"]) for item in committed} >= {(topic, recipe) for _, topic, recipe in GOLDEN_QUERIES}
