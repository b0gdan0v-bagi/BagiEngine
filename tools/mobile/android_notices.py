#!/usr/bin/env python3
"""Adds the Android NDK's licence texts to the third-party notices file of an Android build, and checks that an APK carries them.

The engine's bundler writes the notices file from the tables of THIRD_PARTY_NOTICES.md; the NDK's texts lie outside any checkout, so
they cannot be table rows. `append` runs after the bundler's step (the POST_BUILD step of be_add_third_party_notices, cmake/BagiNotices.cmake,
on an Android build) and adds one marked section to the file the bundler just wrote. A second run, or a run after the bundler
rewrote the file, gives the same bytes: the section is cut from its marker line on and made again. It exits 1, naming the path, when a
text is missing, so a release cannot lose them silently, and leaves the file untouched then.

    python3 tools/mobile/android_notices.py append --notices <file> --ndk <ndk folder> [--build-type Debug]
    python3 tools/mobile/android_notices.py verify --apk <apk>

The texts: the LLVM runtime's (libc++, libc++abi, libunwind, compiler-rt) and bionic's (crtbegin_so.o, crtend_so.o) always; the NDK's
cpufeatures (its NOTICE and the BSD text at the head of cpu-features.c) for a Debug build only, because a release link drops it
(THIRD_PARTY_NOTICES.md, "Android builds"). `verify` reads assets/THIRD_PARTY_NOTICES.txt out of the APK and checks that the
section and the two always-present texts are there, each with a body. Exit codes: 0, 1 (a problem, one line each), 2 (bad usage).
Standard library only; tools/mobile/tests/test_android_notices.py.
"""

from __future__ import annotations

import argparse
import re
import sys
import zipfile
from dataclasses import dataclass
from pathlib import Path

EXIT_OK = 0
EXIT_FAIL = 1

# The text (and the layout of a section) is the one a game's own copy of this script wrote, so that copy and this one cut and
# rewrite each other's section to the same bytes.
MARKER = "ANDROID NDK LICENCE TEXTS (appended by tools/android_notices.py)"
APK_ENTRY = "assets/THIRD_PARTY_NOTICES.txt"
RULE = "=" * 78
SUB_RULE = "-" * 78
TITLE_PREFIX = "Licence text: "
FILE_PREFIX = "NDK file: "
INTRO = (
    "These texts come from the Android NDK that built the libraries of this APK; they are in none of the tables above.\n"
    "SDL's Java code and its launcher icon are part of SDL and under the SDL licence text above.\n"
)

LLVM_TITLE = "LLVM runtime: libc++, libc++abi, libunwind, compiler-rt (the LLVM Project)"
BIONIC_TITLE = "bionic: crtbegin_so.o, crtend_so.o (Android Open Source Project)"
CPUFEATURES_TITLE = "cpufeatures (Android Open Source Project)"
CPUFEATURES_HEADER_TITLE = "cpufeatures: the BSD text of cpu-features.c (Android Open Source Project)"
REQUIRED_TITLES = (LLVM_TITLE, BIONIC_TITLE)

# Relative to the NDK folder; <host> is the one folder of toolchains/llvm/prebuilt
PREBUILT = "toolchains/llvm/prebuilt"
CPUFEATURES = "sources/android/cpufeatures"
LLVM_NOTICE = "NOTICE"
BIONIC_NOTICE = "sysroot/NOTICE"

BLOCK = re.compile(
    rf"^{SUB_RULE}\n{re.escape(TITLE_PREFIX)}(?P<title>[^\n]+)\n{re.escape(FILE_PREFIX)}(?P<file>[^\n]+)\n{SUB_RULE}\n(?P<body>.*?)"
    rf"(?=^{SUB_RULE}\n{re.escape(TITLE_PREFIX)}|\Z)",
    re.DOTALL | re.MULTILINE,
)


@dataclass(frozen=True)
class Part:
    title: str
    path: Path
    shown_path: str
    leading_comment: bool = False  # only the first block comment of the file: a source file's licence text


def read_text(path: Path) -> str:
    text = path.read_bytes().decode("utf-8", errors="replace").replace("\r\n", "\n")
    return text.strip("\n") + "\n"


def leading_comment(text: str) -> str | None:
    end = text.find("*/")
    return text[: end + 2] + "\n" if text.lstrip().startswith("/*") and end >= 0 else None


def host_folder(ndk: Path) -> tuple[Path | None, str | None]:
    prebuilt = ndk / PREBUILT
    hosts = sorted(path for path in prebuilt.glob("*") if path.is_dir()) if prebuilt.is_dir() else []
    if len(hosts) == 1:
        return hosts[0], None
    if not hosts:
        return None, f"{prebuilt.as_posix()}: no host folder"
    return None, f"{prebuilt.as_posix()}: more than one host folder ({', '.join(path.name for path in hosts)}), cannot tell which built this"


def parts_for(ndk: Path, host: Path, debug: bool) -> list[Part]:
    parts = [
        Part(LLVM_TITLE, host / LLVM_NOTICE, f"{PREBUILT}/{host.name}/{LLVM_NOTICE}"),
        Part(BIONIC_TITLE, host / BIONIC_NOTICE, f"{PREBUILT}/{host.name}/{BIONIC_NOTICE}"),
    ]
    if debug:
        parts.append(Part(CPUFEATURES_TITLE, ndk / CPUFEATURES / "NOTICE", f"{CPUFEATURES}/NOTICE"))
        parts.append(Part(CPUFEATURES_HEADER_TITLE, ndk / CPUFEATURES / "cpu-features.c", f"{CPUFEATURES}/cpu-features.c", True))
    return parts


def render_section(parts: list[Part]) -> tuple[str, list[str]]:
    problems = []
    out = [MARKER, RULE, "", INTRO]
    for part in parts:
        if not part.path.is_file():
            problems.append(f"{part.path.as_posix()}: the NDK's text is not there ({part.title})")
            continue
        text = read_text(part.path)
        if part.leading_comment:
            text = leading_comment(text)
            if text is None:
                problems.append(f"{part.path.as_posix()}: no leading comment with the licence text")
                continue
        out += [SUB_RULE, TITLE_PREFIX + part.title, FILE_PREFIX + part.shown_path, SUB_RULE, text]
    return "\n".join(out), problems


def with_section(current: str, section: str) -> str:
    """The file text with `section` as its last part: what stands before the marker line is kept as the engine wrote it."""
    found = re.search(rf"^{re.escape(MARKER)}$", current, re.MULTILINE)
    head = current[: found.start()] if found else current
    if found and head.endswith("\n"):
        head = head[:-1]  # the blank line this tool put before the section
    if head and not head.endswith("\n"):
        head += "\n"
    return head + "\n" + section


def append(notices: Path, ndk: Path, build_type: str) -> list[str]:
    if not notices.is_file():
        return [f"{notices}: the notices file the engine writes is not there"]
    host, problem = host_folder(ndk)
    if host is None:
        return [problem]
    section, problems = render_section(parts_for(ndk, host, build_type.lower() == "debug"))
    if problems:
        return problems
    current = notices.read_bytes().decode("utf-8", errors="replace")
    result = with_section(current, section)
    if result != current:
        notices.write_bytes(result.encode("utf-8"))
    return []


def verify(apk: Path) -> list[str]:
    try:
        with zipfile.ZipFile(apk) as archive:
            if APK_ENTRY not in archive.namelist():
                return [f"{apk}: no {APK_ENTRY}"]
            text = archive.read(APK_ENTRY).decode("utf-8", errors="replace")
    except (OSError, zipfile.BadZipFile) as error:
        return [f"{apk}: not readable as an APK ({error})"]
    found = re.search(rf"^{re.escape(MARKER)}$", text, re.MULTILINE)
    if not found:
        return [f"{apk}: {APK_ENTRY} has no section '{MARKER}'"]
    bodies = {block["title"]: block["body"] for block in BLOCK.finditer(text, found.end())}
    problems = []
    for title in REQUIRED_TITLES:
        if title not in bodies:
            problems.append(f"{apk}: the section has no text '{title}'")
        elif not bodies[title].strip():
            problems.append(f"{apk}: the text '{title}' is empty")
    return problems


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest="command", required=True)
    add = commands.add_parser("append", help="add the NDK's texts to the notices file of the build")
    add.add_argument("--notices", required=True, type=Path)
    add.add_argument("--ndk", required=True, type=Path)
    add.add_argument("--build-type", default="", help="Debug adds cpufeatures")
    check = commands.add_parser("verify", help="check that an APK carries the section")
    check.add_argument("--apk", required=True, type=Path)
    options = parser.parse_args(argv)
    problems = append(options.notices, options.ndk, options.build_type) if options.command == "append" else verify(options.apk)
    for problem in problems:
        print(problem, file=sys.stderr)
    return EXIT_FAIL if problems else EXIT_OK


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
