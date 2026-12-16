"""check_editor_commands.py on small headers made in a temp folder."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import check_editor_commands as check  # noqa: E402

HEADER = "EditorCommands.h"

TEMPLATE = """\
namespace BECore {{
    CORE_ENUM(EditorCommandCategory, uint8_t,
              File,  ///< the project
              View   ///< the editor itself
    )
    namespace EditorCommandIds {{
{body}
    }}  // namespace EditorCommandIds
}}  // namespace BECore
"""

CLEAN = """\
        BE_EDITOR_COMMAND(kFileQuit, "file.quit", CATEGORY = File);
        /// Doc comment
        BE_EDITOR_COMMAND(kViewPalette, "view.palette", CATEGORY = View);"""


def write(root: Path, body: str, text: str = TEMPLATE) -> None:
    (root / HEADER).write_text(text.format(body=body), encoding="utf-8")


def run(root: Path, capsys) -> tuple[int, list[str]]:
    code = check.main(["--root", str(root), "--header", HEADER])
    return code, capsys.readouterr().out.splitlines()


def test_a_clean_header_is_exit_zero_with_no_output(tmp_path, capsys):
    write(tmp_path, CLEAN)
    assert run(tmp_path, capsys) == (0, [])


def test_a_constant_declared_the_old_way_is_untagged_with_its_line(tmp_path, capsys):
    write(tmp_path, CLEAN + '\n        inline constexpr auto kViewOld = "view.old"_intern;')
    code, lines = run(tmp_path, capsys)
    assert code == 1
    assert lines[0].startswith(f"{HEADER}:10: [untagged] kViewOld has no category")
    assert lines[-1] == "1 editor command finding(s) to fix"


def test_a_constexpr_without_inline_is_untagged_too(tmp_path, capsys):
    write(tmp_path, '        constexpr auto kOld = "old"_intern;')
    code, lines = run(tmp_path, capsys)
    assert code == 1 and "[untagged] kOld" in lines[0]


def test_an_old_constant_in_a_comment_or_outside_the_namespace_is_not_a_finding(tmp_path, capsys):
    write(tmp_path, CLEAN + '\n        // inline constexpr auto kOld = "old"_intern;')
    (tmp_path / HEADER).write_text((tmp_path / HEADER).read_text() + 'inline constexpr auto kElsewhere = 1;\n', encoding="utf-8")
    assert run(tmp_path, capsys) == (0, [])


def test_a_category_that_is_no_enumerator_names_the_marker_line(tmp_path, capsys):
    write(tmp_path, CLEAN + '\n        BE_EDITOR_COMMAND(kBad, "bad", CATEGORY = Foo);')
    code, lines = run(tmp_path, capsys)
    assert code == 1
    assert lines[0] == f"{HEADER}:10: [category] kBad names the category 'Foo', which is no enumerator of EditorCommandCategory"


def test_a_category_the_enum_does_not_list_is_a_finding(tmp_path, capsys):
    write(tmp_path, '        BE_EDITOR_COMMAND(kA, "a", CATEGORY = Agents);  // the enum has File and View only')
    code, lines = run(tmp_path, capsys)
    assert code == 1 and "[category]" in lines[0]


@pytest.mark.parametrize("marker, fragment", [
    ('BE_EDITOR_COMMAND(kA, "a");', "has no CATEGORY"),
    ('BE_EDITOR_COMMAND(kA, "a", ICON = x);', "unknown option 'ICON'"),
    ('BE_EDITOR_COMMAND(kA, a, CATEGORY = File);', "plain string literal"),
    ('BE_EDITOR_COMMAND(kA, "a", CATEGORY = File;', "no closing ')'"),
])
def test_a_marker_the_generator_cannot_read_is_a_marker_finding(tmp_path, capsys, marker, fragment):
    write(tmp_path, "        " + marker)
    code, lines = run(tmp_path, capsys)
    assert code == 1
    assert f"{HEADER}:7: [marker]" in lines[0] and fragment in lines[0]


def test_findings_are_sorted_by_line(tmp_path, capsys):
    write(tmp_path, 'BE_EDITOR_COMMAND(kB, "b", CATEGORY = Foo);\ninline constexpr auto kA = 1;')
    _, lines = run(tmp_path, capsys)
    assert [line.split(":")[1] for line in lines[:-1]] == ["7", "8"]


@pytest.mark.parametrize("text", [
    "namespace EditorCommandIds {}\n",
    "CORE_ENUM(EditorCommandCategory, uint8_t, File)\n",
])
def test_a_header_of_another_shape_is_exit_two(tmp_path, capsys, text):
    (tmp_path / HEADER).write_text(text, encoding="utf-8")
    assert run(tmp_path, capsys) == (2, [])


def test_a_missing_header_is_exit_two(tmp_path, capsys):
    assert run(tmp_path, capsys)[0] == 2


def test_a_missing_root_and_an_unknown_option_are_exit_two(tmp_path):
    assert check.main(["--root", str(tmp_path / "missing")]) == 2
    assert check.main(["--no-such-option"]) == 2
