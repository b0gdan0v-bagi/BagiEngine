"""export_app_guide.py: an app's guide topics to assets/mcp/app.json, and what it refuses before the editor's server would."""

import json
from pathlib import Path

import pytest

import export_app_guide

RECIPE = "## Open a map\n<!-- keywords: open, map, level -->\n\n1. `editor_command(id=\"document.open\", argument=\"map/pond\")` opens it.\n"
TOPIC = f"# The maps of the app\n\nA map is a grid.\n\n{RECIPE}"


def app(tmp_path: Path, **topics: str) -> Path:
    for name, text in topics.items():
        source = tmp_path / "mcp" / "guide" / f"{name}.md"
        source.parent.mkdir(parents=True, exist_ok=True)
        source.write_text(text, encoding="utf-8")
    return tmp_path


def run(root: Path, *flags: str) -> int:
    return export_app_guide.main(["--root", str(root), *flags])


def test_the_topics_and_their_recipes_are_written_without_keyword_lines(tmp_path):
    root = app(tmp_path, maps=TOPIC, levels="# Levels\n\n## Add one\n<!-- keywords: add, level, new -->\nText.\n")

    assert run(root) == 0
    content = json.loads((root / "assets" / "mcp" / "app.json").read_text(encoding="utf-8"))

    assert content["format"] == 1
    assert [topic["topic"] for topic in content["topics"]] == ["levels", "maps"]
    maps = content["topics"][1]
    assert maps["summary"] == "The maps of the app" and maps["text"].startswith("# The maps of the app\n")
    assert "## Open a map" in maps["text"] and "keywords" not in maps["text"]
    recipe = content["recipes"][1]
    assert (recipe["topic"], recipe["recipe"], recipe["title"], recipe["keywords"]) == ("maps", "open-a-map", "Open a map", ["open", "map", "level"])
    assert recipe["text"].startswith("## Open a map\n") and "keywords" not in recipe["text"]
    assert run(root, "--check") == 0


@pytest.mark.parametrize(
    "name,text,says",
    [
        ("Maps", TOPIC, "a topic name is"),
        ("my-maps", TOPIC, "a topic name is"),
        ("scenes", TOPIC, "has a topic 'scenes' already"),
        ("app", TOPIC, "has a topic 'app' already"),
        ("maps", "A map.\n\n" + RECIPE, "the first line is"),
        ("maps", f"# {'x' * 101}\n\n{RECIPE}", "summary is over 100 bytes"),
        ("maps", "# Maps\n\nNo section.\n", "no recipe"),
        ("maps", "# Maps\n\n## Open\n<!-- keywords: open, map -->\nText.\n", "has 2 keywords"),
        ("maps", "# Maps\n\n## Open\nText.\n", "has 0 keywords"),
        ("maps", f"# Maps\n\n## Open\n<!-- keywords: a, b, c -->\n{'x' * 2000}\n", "the limit is 2000"),
        ("maps", "# Maps\n\n## Карта\n<!-- keywords: a, b, c -->\nText.\n", "no letter or digit of ASCII"),
        ("maps", "# Maps\n\n" + "x\n" * 9000 + RECIPE, "over 16384 bytes"),
        ("maps", TOPIC + "\nThen `launch_app()`.\n", "no tool launch_app()"),
    ],
)
def test_a_source_the_server_would_refuse_writes_nothing(tmp_path, capsys, name, text, says):
    root = app(tmp_path, **{name: text})

    assert run(root) == 3
    assert says in capsys.readouterr().err
    assert not (root / "assets").exists()


def test_more_topics_than_the_server_reads_are_refused(tmp_path, capsys):
    root = app(tmp_path, **{f"topic{index}": TOPIC for index in range(17)})

    assert run(root) == 3 and "17 topics, the limit is 16" in capsys.readouterr().err


def test_a_file_over_the_limit_is_refused(tmp_path, capsys):
    # Each topic is within its own bound, and the recipes repeat in the file
    sections = "".join(f"## Part {index}\n<!-- keywords: a, b, c -->\n{'x' * 1900}\n" for index in range(8))
    root = app(tmp_path, **{f"topic{index}": f"# Parts\n\n{sections}" for index in range(5)})

    assert run(root) == 3 and "the limit is 131072" in capsys.readouterr().err


def test_a_stale_file_fails_the_check_and_is_not_written_by_it(tmp_path, capsys):
    root = app(tmp_path, maps=TOPIC)
    assert run(root, "--check") == 1 and not (root / "assets").exists()
    assert run(root) == 0

    output = root / "assets" / "mcp" / "app.json"
    written = output.read_bytes()
    app(tmp_path, maps=TOPIC.replace("a grid", "a table"))

    assert run(root, "--check") == 1 and "is stale" in capsys.readouterr().err
    assert output.read_bytes() == written


@pytest.mark.parametrize("flags", [(), ("--check",)])
def test_a_file_with_no_source_left_is_reported_and_kept(tmp_path, capsys, flags):
    root = app(tmp_path, maps=TOPIC)
    assert run(root) == 0
    (root / "mcp" / "guide" / "maps.md").unlink()

    assert run(root, *flags) == 1
    assert "delete it" in capsys.readouterr().err and (root / "assets" / "mcp" / "app.json").is_file()


def test_an_app_without_a_guide_has_nothing_to_write(tmp_path):
    assert run(tmp_path) == 0 and run(tmp_path, "--check") == 0
    assert not (tmp_path / "assets").exists()
