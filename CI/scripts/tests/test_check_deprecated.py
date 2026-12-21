"""check_deprecated.py on small git repositories made in a temp folder."""

import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import check_deprecated as deprecated  # noqa: E402

OLD = '[[deprecated("use New")]] void Old();\n'


def git(root: Path, *args: str) -> None:
    identity = ["-c", "user.name=test", "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false"]
    subprocess.run(["git", "-C", str(root), *identity, *args], check=True, capture_output=True)


def commit(root: Path, files: dict[str, str]) -> None:
    for relative, text in files.items():
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    git(root, "add", "-A")
    git(root, "commit", "-q", "--allow-empty", "-m", "files")


def released(root: Path, files: dict[str, str], tag: str = "v0.1.0") -> Path:
    git(root, "init", "-q")
    commit(root, files)
    git(root, "tag", tag)
    return root


def run(capsys, root: Path, *args: str) -> tuple[int, str]:
    code = deprecated.main(["--root", str(root), *args])
    return code, capsys.readouterr().out


@pytest.mark.parametrize(
    "source, name",
    [
        (OLD, "Old"),
        ('[[deprecated("use New")]]\nvoid Old(int value);\n', "Old"),
        ('[[nodiscard]] [[deprecated("use New")]] bool Old(const Path& path) const;\n', "Old"),
        ('[[deprecated("use New")]] [[nodiscard]] Node Old(Node root,\n                          StringView what);\n', "Old"),
        ('[[nodiscard, deprecated("use New")]] static Library& Old();\n', "Old"),
        ('[[deprecated("use New")]] FunctionRef<void(Session&)> Old() const;\n', "Old"),
        ('template <typename T>\nusing Old [[deprecated("use New")]] = New<T>;\n', "Old"),
        ('template <class... Ts>\nstruct [[deprecated("use New")]] Old : Ts... {\n};\n', "Old"),
        ('class [[deprecated("use New")]] Old final : public Base {};\n', "Old"),
        ('[[deprecated("use New")]] static constexpr int Old = kNew;\n', "Old"),
        ('[[deprecated("use New")]] constexpr uint32_t Old{kNew};\n', "Old"),
        ('enum Kind { Old [[deprecated("use New")]], Other };\n', "Old"),
        ("[[deprecated]] int Old;\n", "Old"),
        ('[[deprecated("use New")]] bool operator==(const Value& other) const;\n', "operator =="),
        ('[[deprecated("use New")]] void (*Old)(int);\n', "Old"),
        ('[[deprecated("use " "New")]] alignas(16) float Old[4];\n', "Old"),
    ],
)
def test_each_form_of_a_declaration_gives_its_name(tmp_path, capsys, source, name):
    root = released(tmp_path, {"src/Old.h": "#pragma once\n" + source})
    code, out = run(capsys, root)
    message = "" if "[[deprecated]]" in source else ": use New"
    assert code == 0 and out.startswith("src/Old.h:") and out.splitlines()[0].endswith(f": {name}{message}")


@pytest.mark.parametrize(
    "text, name",
    [
        ('function(be_old)\n    message(DEPRECATION "be_old() is old, "\n        "call be_new()")\nendfunction()\n', "be_old"),
        ('message(DEPRECATION "OLD_OPTION is old")\n', "message(DEPRECATION)"),
    ],
)
def test_a_cmake_deprecation_is_listed(tmp_path, capsys, text, name):
    root = released(tmp_path, {"cmake/Old.cmake": text})
    assert f": {name}: " in run(capsys, root)[1]


def test_comments_strings_and_vendored_code_hold_no_name(tmp_path, capsys):
    root = released(
        tmp_path,
        {
            "src/Text.cpp": '// [[deprecated("use New")]] void Old();\nconst char* kText = "[[deprecated]] int Old;";\n',
            "cmake/Text.cmake": '# message(DEPRECATION "old")\n',
            "external/lib/Old.h": OLD,
            "src/Modules/fmt/Old.h": OLD,
        },
    )
    assert run(capsys, root, "--fail") == (0, "no deprecated name of the tree was already in v0.1.0\n")


def test_a_name_marked_after_the_release_is_not_listed(tmp_path, capsys):
    root = released(tmp_path, {"src/Old.h": OLD + '[[deprecated("use Other")]] void Changed();\n'})
    commit(root, {"src/Old.h": OLD + '[[deprecated("use Another")]] void Changed();\n[[deprecated("use New")]] void Young();\n'})
    code, out = run(capsys, root)
    assert code == 0 and "Old" in out and "Young" not in out and "Changed" not in out


def test_a_moved_file_keeps_the_age_of_its_names(tmp_path, capsys):
    root = released(tmp_path, {"src/Old.h": OLD})
    git(root, "mv", "src/Old.h", "src/Moved.h")
    assert "src/Moved.h:1: Old: use New\n" in run(capsys, root)[1]


def test_fail_exits_1_only_while_something_is_listed(tmp_path, capsys):
    root = released(tmp_path, {"src/Old.h": OLD})
    assert run(capsys, root, "--fail")[0] == 1
    commit(root, {"src/Old.h": "void New();\n"})
    assert run(capsys, root, "--fail")[0] == 0


def test_the_release_is_the_highest_version_merged_into_head(tmp_path, capsys):
    root = released(tmp_path, {"src/Old.h": "\n"}, tag="v0.9.0")
    commit(root, {"src/Old.h": OLD})
    git(root, "tag", "v0.10.0")
    git(root, "tag", "v1.0.0-draft")
    assert "that v0.10.0 already had" in run(capsys, root)[1]
    assert "was already in v0.9.0" in run(capsys, root, "--since", "v0.9.0")[1]


@pytest.mark.parametrize("args", [(), ("--since", "v9.9.9")])
def test_no_release_tag_exits_2(tmp_path, capsys, args):
    git(tmp_path, "init", "-q")
    commit(tmp_path, {"src/Old.h": OLD})
    assert run(capsys, tmp_path, *args)[0] == 2
