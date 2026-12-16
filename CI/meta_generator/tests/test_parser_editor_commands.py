"""BE_EDITOR_COMMAND: the parser reads name, id and category, and keeps a marker it cannot read with an error."""

import textwrap

import pytest

from core.parser import create_parser


@pytest.fixture
def commands(tmp_path):
    """Parse a header: returns the commands of `parse_file`, which still returns (classes, enums)."""
    counter = [0]

    def run(source: str):
        counter[0] += 1
        path = tmp_path / f"Commands{counter[0]}.h"
        path.write_text(textwrap.dedent(source).lstrip("\n"), encoding="utf-8")
        parser = create_parser([], set())
        classes, enums = parser.parse_file(path)
        assert (classes, enums) == ([], [])
        return parser.last_commands

    return run


def test_a_valid_marker_gives_name_id_category_and_line(commands):
    found = commands("""
        namespace Ids {
            BE_EDITOR_COMMAND(kViewTodo, "view.todo", CATEGORY = Agents);
        }
    """)
    assert [(c.name, c.id, c.category, c.line, c.error) for c in found] == [("kViewTodo", "view.todo", "Agents", 2, "")]


@pytest.mark.parametrize("spelling", [
    'BE_EDITOR_COMMAND(kA, "a.b", CATEGORY=View);',
    'BE_EDITOR_COMMAND( kA ,"a.b" , CATEGORY  =  View );',
    'BE_EDITOR_COMMAND (kA, "a.b", CATEGORY = View)',
    'BE_EDITOR_COMMAND(\n    kA,\n    "a.b",\n    CATEGORY = View);',
])
def test_the_spacing_clang_format_may_write_is_accepted(commands, spelling):
    (command,) = commands(spelling + "\n")
    assert (command.name, command.id, command.category, command.error) == ("kA", "a.b", "View", "")


def test_the_id_is_read_from_the_raw_text_with_its_punctuation(commands):
    (command,) = commands('BE_EDITOR_COMMAND(kA, "a,b(c)//d", CATEGORY = View);\n')
    assert (command.id, command.error) == ("a,b(c)//d", "")


def test_two_markers_in_one_file_keep_their_order(commands):
    found = commands("""
        BE_EDITOR_COMMAND(kB, "b", CATEGORY = File);
        // a comment
        BE_EDITOR_COMMAND(kA, "a", CATEGORY = View);
    """)
    assert [(c.name, c.category, c.line) for c in found] == [("kB", "File", 1), ("kA", "View", 3)]


def test_no_marker_no_commands(commands):
    assert commands("inline constexpr int kA = 1;\n") == []


@pytest.mark.parametrize("source", [
    '#define BE_EDITOR_COMMAND(Name, Id, ...) inline constexpr auto Name = 0\n',
    '#define USE BE_EDITOR_COMMAND(kA, "a", CATEGORY = View)\n',
    '// BE_EDITOR_COMMAND(kA, "a", CATEGORY = View);\n',
    '/* BE_EDITOR_COMMAND(kA, "a", CATEGORY = View); */\n',
    'const char* s = "BE_EDITOR_COMMAND(kA, \\"a\\", CATEGORY = View)";\n',
])
def test_a_marker_in_a_define_a_comment_or_a_string_is_no_marker(commands, source):
    assert commands(source) == []


def test_a_marker_inside_a_class_is_an_error(commands):
    (command,) = commands("""
        struct Holder {
            BE_EDITOR_COMMAND(kA, "a", CATEGORY = View);
        };
    """)
    assert "inside a class" in command.error
    assert command.line == 2


@pytest.mark.parametrize("source, fragment", [
    ('BE_EDITOR_COMMAND(kA, "a");\n', "has no CATEGORY"),
    ('BE_EDITOR_COMMAND(kA, "a", CATEGORY = );\n', "unknown option"),
    ('BE_EDITOR_COMMAND(kA, "a", ICON = x);\n', "unknown option 'ICON'"),
    ('BE_EDITOR_COMMAND(kA, "a", View);\n', "unknown option 'View'"),
    ('BE_EDITOR_COMMAND(kA, "a", CATEGORY = View, CATEGORY = File);\n', "given twice"),
    ('BE_EDITOR_COMMAND(kA, a, CATEGORY = View);\n', "plain string literal"),
    ('BE_EDITOR_COMMAND(kA, "a" "b", CATEGORY = View);\n', "plain string literal"),
    ('BE_EDITOR_COMMAND(kA, "", CATEGORY = View);\n', "plain string literal"),
    ('BE_EDITOR_COMMAND(kA, R"(a)", CATEGORY = View);\n', "plain string literal"),
    ('BE_EDITOR_COMMAND(kA, "a\\n", CATEGORY = View);\n', "plain string literal"),
    ('BE_EDITOR_COMMAND(kA);\n', "needs the id literal"),
    ('BE_EDITOR_COMMAND("a", "b", CATEGORY = View);\n', "no constant name"),
    ('BE_EDITOR_COMMAND(kA, "a", CATEGORY = View;\n', "no closing ')'"),
    ('BE_EDITOR_COMMAND;\n', "needs `("),
])
def test_an_unreadable_marker_is_kept_with_an_error(commands, source, fragment):
    (command,) = commands(source)
    assert fragment in command.error
    assert command.line == 1
