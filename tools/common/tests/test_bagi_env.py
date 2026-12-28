"""The `.env` reader (bagi_env.py)."""

import pytest

import bagi_env


@pytest.mark.parametrize("text, value", [
    ("NAME=plain\n", "plain"),
    ("export NAME = spaced \n", "spaced"),
    ("NAME=box # the Mac\n", "box"),
    ("NAME=a#b\n", "a#b"),
    ('NAME="a # b"  # a comment\n', "a # b"),
    ("NAME='it\"s'\n", 'it"s'),
    ("\ufeffNAME=bom\n", "bom"),
    ("NAME=first\n# NAME=commented\nNAME=last\n", "last"),
    ('OTHER="unclosed\nNAME=\n', ""),
    ("OTHER=1\n", None),
])
def test_the_value_of_a_name(tmp_path, text, value):
    path = tmp_path / ".env"
    path.write_text(text, encoding="utf-8")
    assert bagi_env.env_value(path, "NAME") == value


@pytest.mark.parametrize("data", [b'NAME="secret\n', b'NAME="secret" tail\n', b"NAME=secret\xff\n"])
def test_a_line_that_cannot_be_read_is_an_error_without_the_value(tmp_path, data):
    path = tmp_path / ".env"
    path.write_bytes(data)
    with pytest.raises(bagi_env.EnvError) as raised:
        bagi_env.env_value(path, "NAME")
    assert "secret" not in str(raised.value)


def test_the_environment_comes_first_and_an_empty_value_is_none(tmp_path):
    assert bagi_env.setting("NAME", {}, tmp_path) is None
    (tmp_path / ".env").write_text("NAME=file\nEMPTY=\n", encoding="utf-8")
    assert bagi_env.setting("NAME", {"NAME": "environment"}, tmp_path) == "environment"
    assert bagi_env.setting("NAME", {"NAME": ""}, tmp_path) == "file"
    assert bagi_env.setting("EMPTY", {}, tmp_path) is None
