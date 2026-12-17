"""BE_EDITOR_COMMAND: the generated GetGeneratedEditorCommands, and the errors that stop the run."""

import pytest

COMMANDS = (
    "namespace Ids {\n"
    '    BE_EDITOR_COMMAND(kFileQuit, "file.quit", CATEGORY = File);\n'
    '    BE_EDITOR_COMMAND(kViewTodo, "view.todo", CATEGORY = Agents);\n'
    "}\n"
)
CLASS = "struct Gem {\n    BE_CLASS(Gem)\n    BE_REFLECT_FIELD int kind = 0;\n};\n"


@pytest.fixture
def source(tmp_path):
    directory = tmp_path / "src"
    directory.mkdir()
    return directory


def write(source, **files):
    for name, text in files.items():
        (source / f"{name}.h").write_text(text, encoding="utf-8")


def error_lines(err):
    return [line for line in err.splitlines() if "error: reflection:" in line]


def generated(tmp_path, stem):
    return (tmp_path / "out" / f"{stem}.gen.hpp").read_text(encoding="utf-8")


def test_a_header_with_commands_and_no_class_gets_the_function_in_declaration_order(run_cli, source, tmp_path):
    write(source, Ids=COMMANDS)
    code, _, err = run_cli(source)
    assert code == 0 and error_lines(err) == []
    text = generated(tmp_path, "Ids")
    assert "Span<const ::BECore::GeneratedEditorCommand> GetGeneratedEditorCommands()" in text
    assert text.index('{ "file.quit", ::BECore::EditorCommandCategory::File }') < text.index(
        '{ "view.todo", ::BECore::EditorCommandCategory::Agents }')


def test_a_header_with_a_class_and_commands_has_both(run_cli, source, tmp_path, include_gen):
    write(source, Ids=CLASS + COMMANDS)
    include_gen(source, "Ids")
    code, _, err = run_cli(source)
    assert code == 0 and error_lines(err) == []
    text = generated(tmp_path, "Ids")
    assert "Gem::Serialize" in text
    assert '{ "view.todo", ::BECore::EditorCommandCategory::Agents }' in text


def test_a_header_with_a_class_and_no_command_has_no_function(run_cli, source, tmp_path, include_gen):
    write(source, Gem=CLASS)
    include_gen(source, "Gem")
    code, _, _ = run_cli(source)
    assert code == 0
    assert "GetGeneratedEditorCommands" not in generated(tmp_path, "Gem")


def test_a_marker_with_no_category_stops_the_run_with_the_line(run_cli, source):
    write(source, Ids='namespace Ids {\n    BE_EDITOR_COMMAND(kA, "a");\n}\n')
    code, _, err = run_cli(source)
    assert code == 1
    (line,) = error_lines(err)
    assert line.endswith('Ids.h:2: error: reflection: BE_EDITOR_COMMAND(kA, "a") has no CATEGORY = <name>: every command needs a category')


def test_the_error_is_printed_again_when_the_header_did_not_change(run_cli, source):
    write(source, Ids='BE_EDITOR_COMMAND(kA, "a");\n')
    assert run_cli(source)[0] == 1
    code, _, err = run_cli(source)
    assert code == 1 and len(error_lines(err)) == 1


def test_a_duplicate_id_in_two_files_is_an_error_at_the_later_declaration(run_cli, source):
    write(source,
          A='BE_EDITOR_COMMAND(kA, "same", CATEGORY = File);\n',
          B='\nBE_EDITOR_COMMAND(kB, "same", CATEGORY = File);\n')
    code, _, err = run_cli(source)
    assert code == 1
    (line,) = error_lines(err)
    assert line.endswith('B.h:2: error: reflection: BE_EDITOR_COMMAND id "same" is already declared at A.h:1')


def test_a_duplicate_id_in_one_file_is_an_error(run_cli, source):
    write(source, Ids='BE_EDITOR_COMMAND(kA, "same", CATEGORY = File);\nBE_EDITOR_COMMAND(kB, "same", CATEGORY = File);\n')
    code, _, err = run_cli(source)
    assert code == 1
    (line,) = error_lines(err)
    assert 'Ids.h:2: error: reflection: BE_EDITOR_COMMAND id "same" is already declared at Ids.h:1' in line


def test_a_duplicate_name_in_one_file_is_an_error(run_cli, source):
    write(source, Ids='BE_EDITOR_COMMAND(kA, "a", CATEGORY = File);\nBE_EDITOR_COMMAND(kA, "b", CATEGORY = File);\n')
    code, _, err = run_cli(source)
    assert code == 1
    (line,) = error_lines(err)
    assert line.endswith("Ids.h:2: error: reflection: BE_EDITOR_COMMAND 'kA' is declared twice in this file")


def test_the_same_name_in_two_files_is_fine(run_cli, source):
    write(source, A='BE_EDITOR_COMMAND(kA, "a", CATEGORY = File);\n', B='BE_EDITOR_COMMAND(kA, "b", CATEGORY = File);\n')
    code, _, err = run_cli(source)
    assert code == 0 and error_lines(err) == []


def test_a_manifest_lists_the_header_that_has_only_commands(run_cli, source, tmp_path):
    write(source, Ids=COMMANDS)
    manifest = tmp_path / "manifest.txt"
    code, _, _ = run_cli(source, "--manifest", str(manifest))
    assert code == 0
    assert manifest.read_text(encoding="utf-8").strip().endswith("Ids.gen.hpp")


def test_the_gen_file_is_made_again_when_it_is_gone(run_cli, source, tmp_path):
    write(source, Ids=COMMANDS)
    run_cli(source)
    (tmp_path / "out" / "Ids.gen.hpp").unlink()
    run_cli(source)
    assert (tmp_path / "out" / "Ids.gen.hpp").exists()
