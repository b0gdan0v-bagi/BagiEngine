"""The prompts of the editor's own MCP server (bagi_native_prompts.py): every one reads recipes that the native guide has, and fits its budget."""

import re

import bagi_guide
import bagi_native_prompts as prompts
from bagi_native_prompts import MAX_MESSAGE_BYTES, PROMPTS
from test_guide import REPOSITORY_REFERENCE

NATIVE_RECIPES = {(item.topic, item.recipe): item.text for item in bagi_guide.recipes(bagi_guide.NATIVE)}


def test_the_five_prompts_of_the_guide_are_there_in_order():
    assert [prompt.name for prompt in PROMPTS] == ["change-the-scene", "add-an-object", "check-and-save", "write-a-script", "add-a-model"]


def test_names_are_unique_and_slug_like():
    names = [prompt.name for prompt in PROMPTS]

    assert len(set(names)) == len(names)
    assert all(re.fullmatch(r"[a-z]+(-[a-z]+)*", name) for name in names)


def test_every_read_is_a_recipe_of_the_native_guide_and_each_prompt_reads_two_to_four():
    for prompt in PROMPTS:
        assert 2 <= len(prompt.reads) <= 4, prompt.name
        assert len(set(prompt.reads)) == len(prompt.reads), prompt.name
        for read in prompt.reads:
            assert read in NATIVE_RECIPES, f"{prompt.name} reads {read}"


def test_a_message_is_the_intro_and_the_recipes_under_the_budget_even_with_a_request():
    request = "x" * 2000
    for prompt in PROMPTS:
        message = len(prompt.intro.encode()) + len(request) + sum(len(NATIVE_RECIPES[read].encode()) + 2 for read in prompt.reads)
        assert message <= MAX_MESSAGE_BYTES, f"{prompt.name}: {message} bytes"


def test_the_texts_are_one_sentence_titles_and_short_intros_that_name_no_repository_file():
    for prompt in PROMPTS:
        assert prompt.title and prompt.description.endswith(".") and "\n" not in prompt.description
        assert 2 <= len(re.findall(r"[.!?](?:\s|$)", prompt.intro)) <= 4, prompt.name
        assert not REPOSITORY_REFERENCE.search(prompt.intro + prompt.description), prompt.name


def test_an_intro_says_the_content_is_not_edited_by_hand():
    for prompt in PROMPTS:
        assert "by hand" in prompt.intro, prompt.name


def test_the_argument_is_one_optional_request():
    assert prompts.ARGUMENT == "request" and prompts.ARGUMENT_DESCRIPTION
