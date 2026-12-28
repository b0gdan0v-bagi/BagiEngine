#!/usr/bin/env python3
"""
Run clang-tidy fixes on project sources (readability-braces-around-statements).

Modes:
  --changed  Only files with uncommitted changes (git).
  --all      All C/C++ sources under src/, config/, tools/stress/, tools/demo/ and tools/player/.

Only .cpp and .c files are passed to clang-tidy directly; fixes in included
headers are applied automatically by clang-tidy when processing the .cpp unit.

Requires:
  - clang-tidy on PATH or LIBCLANG_PATH pointing to LLVM bin directory.
  - compile_commands.json in a build/ subdirectory (or specify --build-dir).

After running, apply clang-format to keep consistent style:
  python CI/scripts/format_sources.py --changed
"""

import argparse
import json
import os
import shlex
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

_script_dir = Path(__file__).resolve().parent
if str(_script_dir) not in sys.path:
    sys.path.insert(0, str(_script_dir))

from format_sources import GitError, get_all_source_files, get_changed_files, load_ignore_patterns  # noqa: E402

SOURCE_EXTENSIONS = {".cpp", ".c"}

# Compile-command argument prefixes that clang-tidy cannot handle when the
# corresponding build artefacts (compiled PCH, module map response files) do
# not exist in a configure-only Tidy build.  /FI (force-include) is kept so
# that pch.h is still pulled in as a plain header.
_BAD_ARG_PREFIXES = (
    "/Yu",   # use compiled PCH — .pch file does not exist
    "/Fp",   # path to compiled .pch file — does not exist
    "@",     # response-file (e.g. @*.modmap from C++ module scanning)
)


def find_clang_tidy(project_root: Path) -> Path | None:
    exe = shutil.which("clang-tidy")
    if exe:
        return Path(exe)

    libclang_path = os.environ.get("LIBCLANG_PATH")
    if libclang_path:
        base = Path(libclang_path)
        if sys.platform == "win32":
            candidates = [base / "clang-tidy.exe", base / "bin" / "clang-tidy.exe"]
        else:
            candidates = [base / "clang-tidy", base / "bin" / "clang-tidy"]
        for p in candidates:
            if p.exists():
                return p

    return None


def sysroot_args() -> list[str]:
    """The macOS SDK for clang-tidy: the compile commands of Apple's clang name none, and another clang then finds no standard header."""
    if sys.platform != "darwin":
        return []
    try:
        out = subprocess.run(["xcrun", "--show-sdk-path"], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30)
    except (subprocess.TimeoutExpired, OSError):
        return []
    sdk = out.stdout.strip()
    return [f"--extra-arg=-isysroot{sdk}"] if out.returncode == 0 and sdk else []


def find_compile_commands(project_root: Path, build_dir_arg: str | None) -> Path | None:
    if build_dir_arg:
        candidate = Path(build_dir_arg)
        if not candidate.is_absolute():
            candidate = project_root / candidate
        db = candidate / "compile_commands.json"
        return db if db.exists() else None

    build_root = project_root / "build"
    if not build_root.is_dir():
        return None
    for child in sorted(build_root.iterdir()):
        if child.is_dir():
            db = child / "compile_commands.json"
            if db.exists():
                return db
    return None


def drop_clang_pch(args: list[str]) -> list[str]:
    """Without `-Xclang -include-pch -Xclang <file>`: a PCH is read only by the clang that built it, and clang-tidy is often another one
    (Homebrew's over Apple's). The `-include` of the plain header stays."""
    kept: list[str] = []
    i = 0
    while i < len(args):
        if args[i : i + 3] == ["-Xclang", "-include-pch", "-Xclang"]:
            i += 4
            continue
        kept.append(args[i])
        i += 1
    return kept


def split_windows_command(command: str) -> list[str]:
    """The arguments of a command line by the rules of the MSVC runtime: backslashes are literal unless they precede a quote, and `""`
    inside quotes is a quote. Raises ValueError on a quote that is not closed."""
    args: list[str] = []
    current: list[str] | None = None
    quoted = False
    i = 0
    while i < len(command):
        char = command[i]
        if char in " \t" and not quoted:
            if current is not None:
                args.append("".join(current))
                current = None
            i += 1
            continue
        if current is None:
            current = []
        if char == "\\":
            end = i
            while end < len(command) and command[end] == "\\":
                end += 1
            count = end - i
            if end < len(command) and command[end] == '"':
                current.append("\\" * (count // 2))
                if count % 2:
                    current.append('"')
                    end += 1
            else:
                current.append("\\" * count)
            i = end
        elif char == '"':
            if quoted and command[i + 1 : i + 2] == '"':
                current.append('"')
                i += 2
            else:
                quoted = not quoted
                i += 1
        else:
            current.append(char)
            i += 1
    if quoted:
        raise ValueError("No closing quotation")
    if current is not None:
        args.append("".join(current))
    return args


def filter_compile_commands(db_path: Path, out_dir: Path) -> Path:
    """Write a filtered compile_commands.json to out_dir, every entry as an `arguments` array.

    Strips the PCH flags (MSVC /Yu, /Fp; clang -include-pch) and modmap response-file
    references (@...) that clang-tidy cannot resolve.  The /FI
    force-include flag is preserved so that pch.h is still included as a plain
    header, giving clang-tidy access to all common declarations.
    Raises ValueError for a command that does not split.
    """
    with db_path.open("r", encoding="utf-8") as f:
        entries = json.load(f)

    split = split_windows_command if sys.platform == "win32" else shlex.split
    for entry in entries:
        args = entry.get("arguments")
        if args is None:
            command = entry.pop("command", "")
            try:
                args = split(command)
            except ValueError as e:
                raise ValueError(f"the compile command of {entry.get('file')} does not split: {e}") from e
        entry["arguments"] = drop_clang_pch([a for a in args if not a.startswith(_BAD_ARG_PREFIXES)])

    out_path = out_dir / "compile_commands.json"
    with out_path.open("w", encoding="utf-8") as f:
        json.dump(entries, f, indent=2)
    return out_path


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Run clang-tidy fixes on project sources."
    )
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--changed", action="store_true", help="Process only changed files (git)")
    group.add_argument("--all", action="store_true", help="Process all sources under src/, config/, tools/stress/, tools/demo/ and tools/player/")
    parser.add_argument(
        "--build-dir",
        metavar="PATH",
        help="Path to directory containing compile_commands.json (default: auto-discover build/*/)",
    )
    args = parser.parse_args()

    project_root = Path(__file__).resolve().parent.parent.parent

    clang_tidy = find_clang_tidy(project_root)
    if not clang_tidy:
        print(
            "Error: clang-tidy not found. Add it to PATH or set LIBCLANG_PATH to the LLVM bin directory.",
            file=sys.stderr,
        )
        return 1

    compile_commands_db = find_compile_commands(project_root, args.build_dir)
    if not compile_commands_db:
        hint = (
            f"  Looked in: {args.build_dir}" if args.build_dir else "  Looked in: build/*/"
        )
        print(
            "Error: compile_commands.json not found.\n"
            f"{hint}\n"
            "  Run CMake configuration first (e.g. cmake --preset macos-debug).",
            file=sys.stderr,
        )
        return 1

    print(f"Using compile_commands.json: {compile_commands_db.relative_to(project_root)}")

    # Build a filtered copy of compile_commands.json in a temp directory.
    tmp_dir = Path(tempfile.mkdtemp(prefix="bagi_tidy_"))
    try:
        try:
            filtered_db = filter_compile_commands(compile_commands_db, tmp_dir)
        except ValueError as e:
            print(f"Error: {e}", file=sys.stderr)
            return 1
        build_dir = filtered_db.parent

        ignore_patterns = load_ignore_patterns(project_root)
        if args.changed:
            try:
                files = get_changed_files(project_root, ignore_patterns, SOURCE_EXTENSIONS)
            except GitError as e:
                print(f"Error: {e}", file=sys.stderr)
                return 1
            print(f"Processing {len(files)} changed file(s)...")
        else:
            files = get_all_source_files(project_root, ignore_patterns, SOURCE_EXTENSIONS)
            print(f"Processing {len(files)} file(s)...")

        if not files:
            print("No files to process.")
            return 0

        creationflags = subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0
        failed = []
        extra_args = sysroot_args()
        for path in files:
            rel = path.relative_to(project_root)
            try:
                result = subprocess.run(
                    [str(clang_tidy), "-p", str(build_dir), str(path), "--fix", *extra_args],
                    cwd=project_root,
                    capture_output=True,
                    text=True,
                    encoding="utf-8",
                    errors="replace",
                    timeout=60,
                    creationflags=creationflags,
                )
                if result.returncode != 0:
                    failed.append((str(rel), result.stderr.strip()))
                    print(f"Error: {rel} (clang-tidy exit {result.returncode})", file=sys.stderr)
                    # The diagnostics that say why are on stdout
                    for output in (result.stdout.strip(), result.stderr.strip()):
                        if output:
                            print(output, file=sys.stderr)
                else:
                    print(str(rel))
                    if result.stderr.strip():
                        for stderr_line in result.stderr.strip().splitlines():
                            print(f"  {stderr_line}", file=sys.stderr)
            except (subprocess.TimeoutExpired, Exception) as e:
                failed.append((str(rel), str(e)))
                print(f"Error: {rel} - {e}", file=sys.stderr)

    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)

    print()
    if failed:
        print(f"Failed: {len(failed)} file(s).", file=sys.stderr)
        return 1

    print("Done.")
    print("Reminder: run 'python CI/scripts/format_sources.py --changed' to reformat after tidy fixes.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
