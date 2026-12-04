"""The boundary of the folder: it knows no game, so no file of it uses a game's word."""

import re

from conftest import ARENA_DIR

# Built from pieces: this file is one of those it reads.
GAME_WORDS = [head + tail for head, tail in (
    ("ha", "nd"), ("ha", "nds"), ("lev", "el"), ("lev", "els"), ("poi", "nts"), ("ti", "le"), ("ti", "les"),
    ("mah", "jong"), ("mat", "ch3"), ("che", "ss"),
    ("ру", "ка"), ("ру", "ки"), ("уров", "ень"), ("оч", "ки"))]
# A word ends where the letters end, so `<word>_count` counts as the word and a longer word that merely starts with it does not.
WORD_RE = re.compile(r"(?<![^\W\d_])(?:" + "|".join(GAME_WORDS) + r")(?![^\W\d_])", re.IGNORECASE)


def test_no_file_of_the_folder_uses_a_word_of_a_game():
    found = []
    files = [path for path in ARENA_DIR.rglob("*") if path.is_file() and not {"__pycache__", ".pytest_cache"} & set(path.parts)]
    assert files
    for path in files:
        for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            found += [f"{path.relative_to(ARENA_DIR)}:{number}: {word}" for word in WORD_RE.findall(line)]
    assert found == []


def test_the_check_sees_a_word_in_a_name_and_not_inside_another():
    word = GAME_WORDS[0]
    assert WORD_RE.search(f"a {word.upper()}.") and WORD_RE.search(f"{word}_count")
    assert not WORD_RE.search(f"{word}ler")
