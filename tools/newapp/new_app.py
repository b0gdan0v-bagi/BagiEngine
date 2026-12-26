#!/usr/bin/env python3
"""Writes a new BagiEngine app into a folder of its own: a running app with one scene, in a git repository that carries the
engine as the submodule engine/, ready to configure and build.

    python3 tools/newapp/new_app.py [<folder>] [--name <Name>] [--license mit|apache-2.0|beerware|proprietary]
        [--holder <text>] [--engine-url <url>] [--engine-branch <branch>] [--git-name <n>] [--git-email <e>]
        [--remote <url>] [--todo-area <area>] [--engine-link <dir>] [--no-input]

What is not given is asked on a terminal. With --no-input, or without a terminal, a missing <folder>, --name, --license or
--holder is exit 2. There is no default licence.

  <folder>         has to be missing, empty, or hold only .git; suggested: BagiEngine-<Name>
  --name           ^[A-Z][A-Za-z0-9]{1,30}$ and no name the engine uses; the executable is Bagi<Name>
  --license        written to LICENSE, with --holder and the current year
  --engine-url     default: origin of the checkout that runs this script
  --engine-branch  default: the branch of that checkout (main when it is detached); has to be on --engine-url
  --git-name, --git-email
                   set in the git config of the app and of engine/; without them git's usual settings apply
  --remote         added as origin; nothing is ever pushed
  --todo-area      the app's area in the todo store: adds the todo skills, agents and rules files
  --engine-link    for work on the template: engine/ is a link to an engine checkout (on Windows a junction) and no git
                   repository is made, so the options of the engine and of git do not apply

The template is tools/newapp/template/ of the engine the app carries, so the template and the API match. The files are
staged, never committed. Exit code 0 done, 1 a step failed, 2 a missing or refused value.

Python 3.10+, standard library only.
"""

from __future__ import annotations

import argparse
import datetime
import os
import re
import shutil
import stat
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path, PurePosixPath

EXIT_OK, EXIT_FAILED, EXIT_USAGE = 0, 1, 2
CHECKOUT = Path(__file__).resolve().parents[2]
DEFAULT_ENGINE_URL = "https://github.com/b0gdan0v-bagi/BagiEngine.git"

LICENSES = {
    "mit": "MIT",
    "apache-2.0": "Apache License 2.0",
    "beerware": "Beerware (revision 42)",
    "proprietary": "proprietary, all rights reserved",
}
NAME_PATTERN = re.compile(r"[A-Z][A-Za-z0-9]{1,30}")
AREA_PATTERN = re.compile(r"[a-z][a-z0-9-]*")
ENGINE_AREA = "engine"
# Bagi<Name>, <Name>Module and <Name>Tests of an app must not be targets of the engine; the folders of src/Modules are
# refused besides these
RESERVED_NAMES = (
    "Engine", "App", "Demo", "Stress", "Player", "Runtime", "Test", "Migrate", "RoomStoreCheck", "RoomClientProbe",
    "NativePrograms", "NativeProgramsTool", "NativeProgramSet", "Box2dDeterminismScene", "EngineTestSupport", "TestPch",
    "FuzzTargets", "Fuzzers", "PtyProbe",
    "EngineTests", "VulkanTests", "SdlGpuTests", "WebGlTests", "WebGpuTests", "BagiEngine", "BagiVulkan", "BagiSdlGpu", "BagiWebGl", "BagiWebGpu",
    # Bagi<Name> would be the cook target of an engine executable
    "DemoCook", "StressCook", "PlayerCook",
)

SKILLS = ("build", "clang-format", "strip-pch-includes", "content-edit", "script-port")
TODO_SKILLS = ("todo-loop", "todo-merge", "todo-add", "todo-db", "sync")
TODO_AGENTS = ("todo-architect", "todo-classifier", "todo-developer", "todo-reviewer")

TEMPLATE_DIR = "tools/newapp/template"
# Where the app carries the engine
ENGINE_DIR = "engine"
# Folders of the template that are not a part of every app
LICENSE_DIR, TODO_DIR = "licenses", "todo"
# A text template ends in it, so that the engine's checks never read one as code or as a CLAUDE.md; every other file is
# copied byte for byte
TEXT_SUFFIX = ".in"
CRLF_SUFFIXES = (".bat", ".cmd", ".ps1")
EXECUTABLES = ("CI/setup_venv.sh",)
# Names the template tree cannot carry as they are: git and Claude Code would act on them inside the engine
DOT_NAMES = {
    "gitignore": ".gitignore",
    "clang-format-ignore": ".clang-format-ignore",
    "env.example": ".env.example",
    "claude": ".claude",
}
CONTENT_PLACEHOLDER = re.compile(r"@([A-Za-z][A-Za-z0-9_]*)@")
# Lines a text template keeps only with a todo area, or only without one
TODO_BLOCK = re.compile(r"^@If(No|)Todo@\n(.*?)^@End\1Todo@\n", re.MULTILINE | re.DOTALL)
PATH_PLACEHOLDER = re.compile(r"__([A-Za-z][A-Za-z0-9]*)__")
CXX_SUFFIXES = (".h", ".cpp")
# clang-format keeps every include of <> in one sorted block, and where the app's own headers belong in it depends on its name
INCLUDE_BLOCK = re.compile(r"(?:^#include <[^>\n]+>\n)+", re.MULTILINE)

# The engine starts in the editor, an app has to start playing
EDITOR_MODE, PLAY_MODE = 'mode="Editor"', 'mode="Play"'


class NewAppError(Exception):
    pass


class UsageError(NewAppError):
    """A value that is missing or refused: nothing was written."""


def read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def substitute(pattern: re.Pattern[str], text: str, values: dict[str, str], where: str) -> str:
    def replace(match: re.Match[str]) -> str:
        if match.group(1) not in values:
            raise NewAppError(f"{where}: unknown placeholder {match.group(0)}")
        return values[match.group(1)]

    return pattern.sub(replace, text)


def output_path(relative: PurePosixPath, values: dict[str, str]) -> str:
    """Where the template file @p relative goes in the app."""
    parts = [substitute(PATH_PLACEHOLDER, part, values, str(relative)) for part in relative.parts]
    parts[-1] = parts[-1].removesuffix(TEXT_SUFFIX)
    return "/".join(DOT_NAMES.get(part, part) for part in parts)


def render_file(source: Path, target: str, values: dict[str, str], todo: bool) -> bytes:
    """The bytes of the file @p target of the app, from the template file @p source."""
    if source.suffix != TEXT_SUFFIX:
        return source.read_bytes()
    text = TODO_BLOCK.sub(lambda block: block[2] if (block[1] == "") == todo else "", read_text(source))
    text = substitute(CONTENT_PLACEHOLDER, text, values, str(source))
    if target.endswith(CXX_SUFFIXES):
        text = INCLUDE_BLOCK.sub(lambda block: "".join(sorted(block[0].splitlines(keepends=True))), text)
    if target.endswith(CRLF_SUFFIXES):
        text = text.replace("\n", "\r\n")
    return text.encode("utf-8")


def render_template(template: Path, values: dict[str, str], todo: bool) -> dict[str, bytes]:
    files: dict[str, bytes] = {}
    for source in sorted(template.rglob("*")):
        relative = PurePosixPath(source.relative_to(template).as_posix())
        # A dot name here is litter of a tool (.DS_Store): the template writes its own through DOT_NAMES
        if not source.is_file() or any(part.startswith(".") or part == "__pycache__" for part in relative.parts):
            continue
        if relative.parts[0] == LICENSE_DIR:
            continue
        if relative.parts[0] == TODO_DIR:
            if not todo:
                continue
            relative = relative.relative_to(TODO_DIR)
        target = output_path(relative, values)
        files[target] = render_file(source, target, values, todo)
    return files


def engine_files(engine: Path) -> dict[str, bytes]:
    """What the app takes from the engine itself, so that the template holds no second copy of it."""
    attributes = read_text(engine / ".gitattributes")
    config = read_text(engine / "config" / "ApplicationConfig.xml")
    if EDITOR_MODE not in config:
        raise NewAppError(f"{engine / 'config' / 'ApplicationConfig.xml'}: no {EDITOR_MODE} to make {PLAY_MODE}")
    texts = {
        ".clang-format": read_text(engine / ".clang-format"),
        # A line from the root names a path of the engine
        ".gitattributes": "".join(line for line in attributes.splitlines(keepends=True) if not line.startswith("/")),
        ".claude/settings.json": read_text(engine / ".claude" / "settings.json"),
        "config/ApplicationConfig.xml": config.replace(EDITOR_MODE, PLAY_MODE, 1),
    }
    return {path: text.encode("utf-8") for path, text in texts.items()}


def shared_names(todo: bool) -> list[str]:
    """The skills and agents an app takes from the engine, as paths of the engine and of the app alike."""
    names = [f".claude/skills/{skill}" for skill in SKILLS + (TODO_SKILLS if todo else ())]
    return names + [f".claude/agents/{agent}.md" for agent in TODO_AGENTS if todo]


def shared_links(todo: bool) -> list[tuple[str, str]]:
    """(path in the app, target relative to it) of every link of the app."""
    return [(name, f"../../{ENGINE_DIR}/{name}") for name in shared_names(todo)]


def app_files(engine: Path, args: argparse.Namespace) -> dict[str, bytes]:
    """Every file of the app but the links; all of it is rendered before the first write of one."""
    template = engine / TEMPLATE_DIR
    if not template.is_dir():
        raise NewAppError(f"{engine}: no {TEMPLATE_DIR}, this engine branch cannot start an app")
    todo = bool(args.todo_area)
    missing = [name for name in shared_names(todo) if not (engine / name).exists()]
    if missing:
        raise NewAppError(f"{engine}: lacks {', '.join(missing)}")
    values = {
        "Name": args.name,
        "Holder": args.holder,
        "Year": str(datetime.date.today().year),
        "LicenseName": LICENSES[args.license],
        "Area": args.todo_area,
        "LoginOption": "" if todo else "--no-login",
    }
    files = engine_files(engine) | render_template(template, values, todo)
    files["LICENSE"] = render_file(template / LICENSE_DIR / f"{args.license}{TEXT_SUFFIX}", "LICENSE", values, todo)
    return files


def write_files(folder: Path, files: dict[str, bytes]) -> None:
    for relative, data in files.items():
        path = folder / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        if relative in EXECUTABLES:
            path.chmod(path.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


def make_links(folder: Path, links: list[tuple[str, str]]) -> list[tuple[str, str]]:
    """Makes the links; where the system refuses one, a text file holds its target and the link is returned."""
    refused = []
    for relative, target in links:
        path = folder / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        try:
            os.symlink(os.path.normpath(target), path, target_is_directory=not relative.endswith(".md"))
        except OSError:
            path.write_text(target, encoding="utf-8", newline="")
            refused.append((relative, target))
    return refused


def link_folder(source: Path, link: Path) -> None:
    if sys.platform == "win32":
        import _winapi

        # A junction needs neither Developer Mode nor an administrator
        _winapi.CreateJunction(str(source), str(link))
    else:
        os.symlink(source, link, target_is_directory=True)


def git(cwd: Path, *arguments: str, env: dict[str, str] | None = None, show: bool = False, stdin: str | None = None) -> str:
    """The output of git in @p cwd; with @p show it goes to the terminal instead."""
    sys.stdout.flush()
    result = subprocess.run(["git", *arguments], cwd=cwd, env=env, input=stdin, encoding="utf-8", errors="replace",
                            capture_output=not show)
    if result.returncode:
        detail = (result.stderr or "").strip()
        raise NewAppError(f"git {' '.join(arguments)} failed" + (f": {detail}" if detail else ""))
    return (result.stdout or "").strip()


def git_query(cwd: Path, *arguments: str) -> str:
    """The output of a question to git, empty when git has no answer."""
    try:
        return git(cwd, *arguments)
    except (NewAppError, OSError):
        return ""


def is_local(url: str) -> bool:
    return url.startswith("file://") or Path(url).is_dir()


def default_engine_url() -> str:
    url = git_query(CHECKOUT, "config", "--get", "remote.origin.url")
    if not url:
        return DEFAULT_ENGINE_URL
    # A relative path of origin is relative to the checkout, not to the new app
    return str((CHECKOUT / url).resolve()) if (CHECKOUT / url).is_dir() else url


def default_engine_branch() -> str:
    return git_query(CHECKOUT, "symbolic-ref", "-q", "--short", "HEAD") or "main"


def refused_names() -> set[str]:
    modules = CHECKOUT / "src" / "Modules"
    folders = [entry.name for entry in modules.iterdir() if entry.is_dir()]
    # Without case: the libraries of two modules must differ on a file system that ignores it
    return {name.casefold() for name in (*RESERVED_NAMES, *folders)}


def check_name(text: str) -> str:
    if not NAME_PATTERN.fullmatch(text):
        raise UsageError(f"'{text}' does not match ^{NAME_PATTERN.pattern}$")
    if text.casefold() in refused_names():
        raise UsageError(f"'{text}' is a name the engine uses")
    return text


def check_target(text: str) -> Path:
    folder = Path(text).expanduser().absolute()
    if not text or folder.exists() and (not folder.is_dir() or any(entry.name != ".git" for entry in folder.iterdir())):
        raise UsageError(f"'{text}': the folder has to be missing, empty, or hold only .git")
    return folder


def check_license(text: str) -> str:
    choices = list(LICENSES)
    if text.isdecimal() and 0 < int(text) <= len(choices):
        return choices[int(text) - 1]
    if text not in LICENSES:
        raise UsageError(f"'{text}' is no licence of {', '.join(choices)}")
    return text


def check_holder(text: str) -> str:
    if not text.strip() or "\n" in text:
        raise UsageError("the copyright holder is one line of text")
    return text.strip()


def check_area(text: str) -> str:
    if text and (not AREA_PATTERN.fullmatch(text) or text == ENGINE_AREA):
        raise UsageError(f"'{text}': an area is ^{AREA_PATTERN.pattern}$ and not '{ENGINE_AREA}'")
    return text


def check_branch_on(url: str, branch: str, env: dict[str, str] | None) -> None:
    if not git_query(CHECKOUT, "check-ref-format", "--branch", branch):
        raise UsageError(f"'{branch}' is no branch name")
    try:
        found = git(Path.cwd(), "ls-remote", "--heads", "--", url, f"refs/heads/{branch}", env=env)
    except NewAppError as error:
        raise UsageError(f"the engine at {url} cannot be read: {error}") from error
    if not found:
        raise UsageError(f"the engine at {url} has no branch {branch}: push it, or name another with --engine-branch")


def ask(question: str, suggestion: str = "") -> str:
    hint = f" [{suggestion}]" if suggestion else ""
    try:
        answer = input(f"{question}{hint}: ").strip()
    except EOFError as error:
        raise UsageError("the input ended before every question was answered") from error
    return answer or suggestion


def required(given: str | None, option: str, question: str, check: Callable, interactive: bool, *,
             default: str = "", suggestion: str = ""):
    """The checked value: the given one, else an answer, else @p default. A @p suggestion is offered, never taken unasked."""
    if given is not None:
        return check(given)
    if interactive:
        while True:
            try:
                return check(ask(question, default or suggestion))
            except UsageError as error:
                print(error)
    if default:
        return check(default)
    raise UsageError(f"{option} is required when nothing can be asked")


def optional(given: str | None, question: str, check: Callable, interactive: bool) -> str:
    if given is not None:
        return check(given)
    return required(None, "", question, check, True) if interactive else ""


def suggested_folder(name: str) -> str:
    # Beside the engine's checkout when the script is run from inside it
    base = CHECKOUT.parent if Path.cwd().resolve().is_relative_to(CHECKOUT) else Path()
    return str(base / f"BagiEngine-{name}")


def complete(args: argparse.Namespace, interactive: bool) -> None:
    """Asks for what was not given and checks every value, before anything is written."""
    if args.engine_link:
        submodule_only = ("engine_url", "engine_branch", "git_name", "git_email", "remote")
        given = [f"--{key.replace('_', '-')}" for key in submodule_only if getattr(args, key) is not None]
        if given:
            raise UsageError(f"{', '.join(given)}: not with --engine-link, which makes no git repository")
    elif not shutil.which("git"):
        raise NewAppError("git is not on PATH")

    args.name = required(args.name, "--name", "The app's name in CamelCase", check_name, interactive)
    args.folder = required(args.folder, "<folder>", "The folder of the new app", check_target, interactive,
                           suggestion=suggested_folder(args.name))
    choices = ", ".join(f"{index} {key}" for index, key in enumerate(LICENSES, 1))
    args.license = required(args.license, "--license", f"The licence of the app ({choices})", check_license, interactive)
    args.holder = required(args.holder, "--holder", "The copyright holder", check_holder, interactive)

    if not args.engine_link:
        keep = str
        args.engine_url = required(args.engine_url, "--engine-url", "The engine's repository", keep, interactive,
                                   default=default_engine_url())
        if Path(args.engine_url).is_dir():
            args.engine_url = str(Path(args.engine_url).resolve())
        args.engine_branch = required(args.engine_branch, "--engine-branch", "The engine's branch", keep, interactive,
                                      default=default_engine_branch())
        check_branch_on(args.engine_url, args.engine_branch, git_environment(interactive))
        for key, option in (("git_name", "user.name"), ("git_email", "user.email")):
            current = git_query(Path.cwd(), "config", "--global", "--get", option) or "none"
            question = f"git {option} of the app and its engine/ (git's own: {current}; empty keeps it)"
            setattr(args, key, optional(getattr(args, key), question, keep, interactive))
        args.remote = optional(args.remote, "The remote repository to add as origin (empty: none)", keep, interactive)

    args.todo_area = optional(args.todo_area, "The app's area in the todo store (empty: no store)", check_area, interactive)


def git_environment(interactive: bool) -> dict[str, str] | None:
    # With nobody to answer, git must fail instead of asking for a password
    return None if interactive else os.environ | {"GIT_TERMINAL_PROMPT": "0"}


def stage(folder: Path, files: dict[str, bytes], links: list[tuple[str, str]], refused: list[tuple[str, str]]) -> None:
    made = [relative for relative, target in links if (relative, target) not in refused]
    # -f: an ignore file of the machine must not drop a part of the app
    git(folder, "add", "-f", "--", *files, *made)
    executables = [relative for relative in EXECUTABLES if relative in files]
    if executables:
        git(folder, "update-index", "--chmod=+x", "--", *executables)
    if refused:
        # The index holds real links all the same: CI/setup_venv.ps1 makes them in the tree once the system allows it
        git(folder, "config", "core.symlinks", "false")
        for relative, target in refused:
            blob = git(folder, "hash-object", "-w", "--stdin", stdin=target)
            git(folder, "update-index", "--add", "--cacheinfo", f"120000,{blob},{relative}")


def remove_tree(folder: Path) -> None:
    def writable(function, path, _info) -> None:
        # git writes its objects read-only, which Windows refuses to delete
        os.chmod(path, stat.S_IWRITE)
        function(path)

    shutil.rmtree(folder, onerror=writable)


def fill_repository(args: argparse.Namespace, interactive: bool) -> list[tuple[str, str]]:
    folder = args.folder
    env = git_environment(interactive)
    git(folder, "init", "-b", "main")
    protocol = ["-c", "protocol.file.allow=always"] if is_local(args.engine_url) else []
    git(folder, *protocol, "submodule", "add", "-b", args.engine_branch, "--", args.engine_url, ENGINE_DIR, env=env, show=True)
    engine = folder / ENGINE_DIR
    files = app_files(engine, args)
    git(folder, *protocol, "submodule", "update", "--init", "--recursive", env=env, show=True)
    write_files(folder, files)
    for key, value in (("user.name", args.git_name), ("user.email", args.git_email)):
        if value:
            git(folder, "config", key, value)
            git(engine, "config", key, value)
    links = shared_links(bool(args.todo_area))
    refused = make_links(folder, links)
    stage(folder, files, links, refused)
    if args.remote:
        git(folder, "remote", "add", "origin", args.remote)
    return refused


def create_repository(args: argparse.Namespace, interactive: bool) -> list[tuple[str, str]]:
    folder = args.folder
    # Without its own .git, git would answer for a repository above the folder
    if args.remote and (folder / ".git").exists() and git_query(folder, "remote", "get-url", "origin"):
        raise UsageError(f"{folder} has an origin already: leave --remote out")
    existed = folder.exists()
    folder.mkdir(parents=True, exist_ok=True)
    try:
        return fill_repository(args, interactive)
    except BaseException:
        if not existed:
            remove_tree(folder)
        raise


def create_linked(args: argparse.Namespace) -> list[tuple[str, str]]:
    engine = args.engine_link.resolve()
    files = app_files(engine, args)
    args.folder.mkdir(parents=True, exist_ok=True)
    # The link first: a run that fails on it leaves no app whose engine/ does not lead to the engine
    link_folder(engine, args.folder / ENGINE_DIR)
    write_files(args.folder, files)
    return make_links(args.folder, shared_links(bool(args.todo_area)))


def identity(repository: Path) -> str:
    # "Name <email> <time> <zone>": what git itself would write, whatever it takes it from
    ident = git_query(repository, "var", "GIT_AUTHOR_IDENT")
    return ident.rsplit(" ", 2)[0] if ident else "nobody (set user.name and user.email first)"


def report(args: argparse.Namespace, refused: list[tuple[str, str]]) -> None:
    preset = {"darwin": "macos-debug", "win32": "windows-clang-debug"}.get(sys.platform, "<preset of cmake --list-presets>")
    setup = "CI\\setup_venv.bat" if sys.platform == "win32" else "CI/setup_venv.sh"
    print(f"new_app: Bagi{args.name} is in {args.folder}")
    steps = [f'cd "{args.folder}"']
    if not args.engine_link:
        print("Everything is staged; nothing is committed or pushed.")
        print(f"A commit would be made as {identity(args.folder)}, and in engine/ as {identity(args.folder / ENGINE_DIR)}.")
        if is_local(args.engine_url):
            print(".gitmodules records a local path of the engine: change it before the repository is shared.")
        steps.append(f'git commit -m "Start Bagi{args.name}"')
    if refused:
        print(f"The system refused symbolic links: {len(refused)} links of .claude/ are text files. Switch Developer Mode on "
              "(Settings, System, For developers) and run CI\\setup_venv.bat, which makes them real.")
    steps += [setup, f"cmake --preset {preset}", f"cmake --build --preset {preset}", f"ctest --preset {preset}"]
    if args.remote:
        steps.append("git push -u origin main    (when you want it: the script never pushes)")
    print("Next:", *steps, sep="\n  ")


def parse_args(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", nargs="?", help="the folder of the new app")
    parser.add_argument("--name", help="the app's name")
    parser.add_argument("--license", choices=tuple(LICENSES), help="the app's licence")
    parser.add_argument("--holder", help="the copyright holder of the licence")
    parser.add_argument("--engine-url", help="the engine's repository")
    parser.add_argument("--engine-branch", help="the engine's branch")
    parser.add_argument("--git-name", help="user.name of the app and of engine/")
    parser.add_argument("--git-email", help="user.email of the app and of engine/")
    parser.add_argument("--remote", help="the origin of the app")
    parser.add_argument("--todo-area", help="the app's area in the todo store")
    parser.add_argument("--engine-link", type=Path, metavar="DIR", help="link engine/ to a checkout, make no git repository")
    parser.add_argument("--no-input", action="store_true", help="ask nothing")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    interactive = not args.no_input and sys.stdin.isatty()
    try:
        complete(args, interactive)
        refused = create_linked(args) if args.engine_link else create_repository(args, interactive)
        report(args, refused)
    except (NewAppError, OSError) as error:
        print(f"new_app: {error}", file=sys.stderr)
        return EXIT_USAGE if isinstance(error, UsageError) else EXIT_FAILED
    except KeyboardInterrupt:
        print("new_app: stopped", file=sys.stderr)
        return EXIT_FAILED
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
