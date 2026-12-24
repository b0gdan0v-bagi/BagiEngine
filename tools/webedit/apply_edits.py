"""Applies the edits package of a browser editor (edits_package.py) to a checkout of the app. Standard library only.

    python3 tools/webedit/apply_edits.py <zip> [--root <checkout>] [--content-root <dir>] [--as-app <Name>] [--dry-run] [--diff]

`find_app` says where the app's content is, `plan_changes` says what each file of the package would do (new, update, unchanged,
delete, gone, conflict), `apply_plan` does it, all or nothing, and `main` is the command around them. The rules, the reasons and the
exit codes are in tools/webedit/CLAUDE.md.
"""

import argparse
import difflib
import os
import re
import shutil
import subprocess
import sys
import tempfile
from collections import Counter
from collections.abc import Callable, Sequence
from dataclasses import dataclass, field, replace
from pathlib import Path

from edits_package import Package, PackageError, read_package

# A game's CMake file is found by this call; the other files of a checkout are not looked at
APP_CALL = "be_add_app_executable"
CMAKE_FILE_NAMES = ("CMakeLists.txt",)
CMAKE_FILE_SUFFIX = ".cmake"
SKIPPED_FOLDERS = ("external", "node_modules", ".venv", "dist", ".git")
SKIPPED_FOLDER_PREFIXES = ("build",)
# A folder with this name that has a `.git` is the engine carried by a game (a submodule): its content is not the game's
ENGINE_SUBMODULE = "engine"
DEFAULT_APP_ROOT_VALUE = "${CMAKE_CURRENT_SOURCE_DIR}"
GIT_TIMEOUT_SECONDS = 60
# What a hook or a script that runs this tool may have set; `git -C` would otherwise look at another repository
GIT_ENVIRONMENT_VARIABLES = ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_OBJECT_DIRECTORY", "GIT_COMMON_DIR", "GIT_PREFIX")
NEW_FILE_MODE = 0o644
ENGINE_ROOT = Path(__file__).resolve().parents[2]
CONTENT_VERSION_HEADER = Path("src/Modules/BECore/Config/ContentVersion.h")
CONTENT_VERSION_PATTERN = re.compile(r"\bkContentVersion\s*=\s*(\d+)\s*;")
MIGRATE_TOOL = Path("tools/migrate/migrate.py")
MIGRATE_TIMEOUT_SECONDS = 300
EXIT_OK, EXIT_REFUSED, EXIT_ERROR = 0, 1, 2

NEW, UPDATE, UNCHANGED, DELETE, GONE, CONFLICT = "new", "update", "unchanged", "delete", "gone", "conflict"


class ApplyError(Exception):
    """The edits cannot be applied (no such app, a conflict, a file that would leave the content root); the message says why."""


@dataclass(frozen=True)
class AppRoot:
    app: str
    content_root: Path
    defined_in: Path | None = None


@dataclass(frozen=True)
class GitResult:
    returncode: int
    stdout: bytes


class GitUnavailable(Exception):
    """git cannot be run at all (not installed, a timeout)."""


GitRunner = Callable[..., GitResult]
BaseMigrator = Callable[[dict[str, bytes]], dict[str, bytes]]


def run_git(repo: Path, *args: str) -> GitResult:
    """`git -C <repo> <args>`: a list of arguments, never a shell; the output as bytes. The one place that starts git, so a test can pass another."""
    environment = {name: value for name, value in os.environ.items() if name not in GIT_ENVIRONMENT_VARIABLES}
    try:
        done = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, timeout=GIT_TIMEOUT_SECONDS, env=environment)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise GitUnavailable(str(error)) from None
    return GitResult(done.returncode, done.stdout)


@dataclass(frozen=True)
class Change:
    path: str
    verdict: str
    reason: str = ""
    data: bytes | None = None  # what is written for `new` and `update`
    old: bytes | None = None  # what the checkout has now, for `update` (a diff)


@dataclass
class Plan:
    app_root: AppRoot
    changes: list[Change] = field(default_factory=list)
    warnings: list[str] = field(default_factory=list)

    @property
    def conflicts(self) -> list[Change]:
        return [change for change in self.changes if change.verdict == CONFLICT]


# ---- the game -----------------------------------------------------------------------------------------------------------------


def _skip_folder(parent: Path, name: str) -> bool:
    if name in SKIPPED_FOLDERS or name.startswith(SKIPPED_FOLDER_PREFIXES):
        return True
    return name == ENGINE_SUBMODULE and (parent / name / ".git").exists()


def _strip_comments(text: str) -> str:
    return re.sub(r"#[^\n]*", "", text)


def _call_arguments(text: str, start: int) -> list[str]:
    """The words of the call whose `(` is just before `start`, up to its matching `)`."""
    depth = 1
    position = start
    while position < len(text) and depth:
        if text[position] == "(":
            depth += 1
        elif text[position] == ")":
            depth -= 1
        position += 1
    return text[start:position - 1].split()


def _content_root_of(file: Path, arguments: list[str]) -> Path | None:
    """The folder the call makes the content root, None when it cannot be told from the text (the caller needs --content-root)."""
    value = DEFAULT_APP_ROOT_VALUE
    if "APP_ROOT" in arguments:
        index = arguments.index("APP_ROOT")
        value = arguments[index + 1].strip('"') if index + 1 < len(arguments) else ""
    # In an included .cmake file the current source dir is the includer's, which this text does not name
    if value == DEFAULT_APP_ROOT_VALUE and file.name in CMAKE_FILE_NAMES:
        return file.parent
    return None


def find_app(root: str | os.PathLike, app: str, content_root: str | os.PathLike | None = None) -> AppRoot:
    """Where `app` has its content under the checkout `root`: the folder of the CMakeLists.txt that calls
    `be_add_app_executable(<app>` (APP_ROOT left out or `${CMAKE_CURRENT_SOURCE_DIR}`). `content_root` overrides it and is
    required when the call names another APP_ROOT. ApplyError when the app is not in the checkout."""
    root = Path(root).resolve()
    pattern = re.compile(rf"\b(?i:{APP_CALL})\s*\(\s*{re.escape(app)}(?![A-Za-z0-9_])")
    found: list[tuple[Path, list[str]]] = []
    for folder, names, files in os.walk(root):
        parent = Path(folder)
        names[:] = sorted(name for name in names if not _skip_folder(parent, name))
        for file_name in sorted(files):
            if file_name not in CMAKE_FILE_NAMES and not file_name.endswith(CMAKE_FILE_SUFFIX):
                continue
            try:
                text = _strip_comments((parent / file_name).read_text(encoding="utf-8", errors="replace"))
            except OSError:
                continue
            match = pattern.search(text)
            if match:
                found.append((parent / file_name, _call_arguments(text, match.end())))
    if not found:
        raise ApplyError(f"the app {app!r} is not in {root}: no CMake file calls {APP_CALL}({app} ...). "
                         f"--as-app <Name> applies a package to an app of another name")
    if content_root is None and len(found) > 1:
        listed = ", ".join(str(file.relative_to(root)) for file, _ in found)
        raise ApplyError(f"the app {app!r} is defined in more than one place ({listed}): pass --content-root")
    file, arguments = found[0]
    if content_root is not None:
        folder = Path(content_root).resolve()
    else:
        folder = _content_root_of(file, arguments)
        if folder is None:
            raise ApplyError(f"{file.relative_to(root)}: the content root of {app!r} is not the folder of its CMakeLists.txt "
                             f"(APP_ROOT is set otherwise): pass --content-root")
    if not folder.is_dir():
        raise ApplyError(f"the content root {folder} is not a folder")
    return AppRoot(app, folder, file)


# ---- the base: the file as the page had it ------------------------------------------------------------------------------------


class Base:
    """The files at the page's app commit. `problem` says why there is no base (then `read` gives None for every path)."""

    def __init__(self, git: GitRunner, content_root: Path, commit: str | None, warnings: list[str]):
        self._git = git
        self._root = content_root
        self._commit = commit
        self._prefix = ""
        self._migrated: dict[str, bytes] = {}
        self.problem: str | None = None
        self._open(warnings)

    def _fail(self, problem: str, warnings: list[str]) -> None:
        self.problem = problem
        warnings.append(problem)

    def _run(self, *args: str) -> GitResult | None:
        try:
            return self._git(self._root, *args)
        except GitUnavailable:
            return None

    def _open(self, warnings: list[str]) -> None:
        try:
            prefix = self._git(self._root, "rev-parse", "--show-prefix")
        except GitUnavailable as error:
            self._fail(f"git cannot be run ({error}): every file the checkout has and the package changes is a conflict", warnings)
            return
        if prefix.returncode != 0:
            self._fail(f"{self._root} is not in a git repository: every file the checkout has and the package changes is a conflict", warnings)
            return
        self._prefix = prefix.stdout.decode("utf-8", errors="replace").strip()
        if self._commit is None:
            self._fail("the package names no app commit (commits.game): without the page's base every file the checkout has and "
                       "the package changes is a conflict", warnings)
            return
        known = self._run("rev-parse", "--verify", "--quiet", f"{self._commit}^{{commit}}")
        if known is None or known.returncode != 0:
            self._fail(f"the page's app commit {self._commit} is not in this checkout (fetch it, or merge the branch it was made on): "
                       f"every file the checkout has and the package changes is a conflict", warnings)
            return
        ahead = self._run("rev-list", "--count", f"{self._commit}..HEAD")
        if ahead is not None and ahead.returncode == 0:
            count = int(ahead.stdout.strip() or b"0")
            ancestor = self._run("merge-base", "--is-ancestor", self._commit, "HEAD")
            if ancestor is not None and ancestor.returncode != 0:
                warnings.append(f"the page's app commit {self._commit} is not an ancestor of the checkout's HEAD ({count} commits on this side)")
            elif count:
                warnings.append(f"the checkout is {count} commits past the page's app commit {self._commit}")

    def read(self, path: str) -> bytes | None:
        """The file at the page's commit as a checkout of it would have it (the filters of the repository applied); None when the
        commit has no such file or there is no base."""
        if self.problem is not None:
            return None
        done = self._run("cat-file", "--filters", f"{self._commit}:{self._prefix}{path}")
        return done.stdout if done is not None and done.returncode == 0 else None

    def migrate(self, paths: Sequence[str], migrate_xml: BaseMigrator, warnings: list[str]) -> None:
        """Remembers the `*.xml` files among `paths` as `migrate_xml` brings them to the engine's format: the checkout of an app that
        updated its engine holds them migrated, and the base would otherwise never equal it. A base that does not migrate is a warning
        and counts as committed only, which can add conflicts and never an overwrite."""
        old = {path: data for path in paths if path.endswith(".xml") and (data := self.read(path)) is not None}
        if old:
            try:
                migrated = migrate_xml(old)
            except ApplyError as error:
                warnings.append(f"the base, the files of the page's app commit {self._commit}, does not migrate and counts as committed only: {error}")
                return
            self._migrated = {path: data for path, data in migrated.items() if data != old[path]}

    def versions(self, path: str) -> list[bytes]:
        """The base file as the checkout may hold it: as committed, and migrated when that differs. Empty when there is no base file."""
        was = self.read(path)
        if was is None:
            return []
        return [was, self._migrated[path]] if path in self._migrated else [was]


# ---- the plan -----------------------------------------------------------------------------------------------------------------


def _inside(path: Path, root: Path) -> bool:
    return path == root or root in path.parents


def _blocked(root: Path, target: Path) -> str | None:
    """Why `target` cannot be written or deleted under the content root: it leaves it through a link, a folder is in the way, or a
    file is where a folder has to be. None when it can."""
    real_root = root.resolve()
    if not _inside(target.resolve(), real_root):
        return "leaves the content root through a link"
    if target.is_dir():
        return "is a folder in the checkout"
    for parent in target.parents:
        if parent == root:
            break
        if parent.exists() and not parent.is_dir():
            return f"has a file in its way: {parent.relative_to(root).as_posix()}"
    return None


def _engine_warning(git: GitRunner, engine_root: Path, engine_commit: str | None) -> str | None:
    if engine_commit is None:
        return None
    try:
        head = git(engine_root, "rev-parse", "HEAD")
    except GitUnavailable:
        return None
    if head.returncode != 0:
        return None
    current = head.stdout.decode("ascii", errors="replace").strip()
    if current.startswith(engine_commit) or engine_commit.startswith(current):
        return None
    return f"the page was built from engine commit {engine_commit}, this engine is at {current[:12]}"


def _classify_write(path: str, data: bytes, target: Path, base: Base, root: Path) -> Change:
    blocked = _blocked(root, target)
    if blocked:
        return Change(path, CONFLICT, blocked)
    if not target.exists():
        was = base.read(path)
        if was is not None:
            return Change(path, CONFLICT, "was deleted in the checkout after the page's commit; the package changes it")
        return Change(path, NEW, data=data)
    current = target.read_bytes()
    if current == data:
        return Change(path, UNCHANGED)
    if base.problem is not None:
        return Change(path, CONFLICT, f"differs from the checkout's file and the base is unknown: {base.problem}")
    was = base.versions(path)
    if not was:
        return Change(path, CONFLICT, "the checkout has a file the page's commit did not have")
    if current in was:
        return Change(path, UPDATE, data=data, old=current)
    return Change(path, CONFLICT, "changed in the checkout (committed or not) and in the package")


def _classify_delete(path: str, target: Path, base: Base, root: Path) -> Change:
    blocked = _blocked(root, target)
    if blocked:
        return Change(path, CONFLICT, blocked)
    if not target.exists():
        return Change(path, GONE)
    current = target.read_bytes()
    if base.problem is not None:
        return Change(path, CONFLICT, f"the package deletes it and the base is unknown: {base.problem}")
    if current in base.versions(path):
        return Change(path, DELETE, old=current)
    return Change(path, CONFLICT, "changed in the checkout and deleted in the package")


def plan_changes(package: Package, app_root: AppRoot, git: GitRunner = run_git, engine_root: Path = ENGINE_ROOT,
                 migrate_base: BaseMigrator | None = None) -> Plan:
    """What applying `package` to the content root would do, file by file; nothing is written. The comparison is of bytes: an
    uncommitted edit of the checkout counts as a change on its side. `migrate_base` brings the base's xml files to the format the
    package's were migrated to (the checkout may have been migrated since the page's commit)."""
    root = app_root.content_root
    plan = Plan(app_root)
    commits = package.manifest.commits
    base = Base(git, root, commits.get("game"), plan.warnings)
    if migrate_base is not None:
        base.migrate([*package.files, *package.manifest.deleted], migrate_base, plan.warnings)
    warning = _engine_warning(git, engine_root, commits.get("engine"))
    if warning:
        plan.warnings.append(warning)
    for path in sorted(package.files):
        plan.changes.append(_classify_write(path, package.files[path], root / path, base, root))
    for path in sorted(package.manifest.deleted):
        plan.changes.append(_classify_delete(path, root / path, base, root))
    return plan


# ---- applying -----------------------------------------------------------------------------------------------------------------


def write_atomically(target: Path, data: bytes) -> None:
    """The file appears whole or not at all: a temporary file in the same folder, renamed over the target."""
    target.parent.mkdir(parents=True, exist_ok=True)
    descriptor, temporary = tempfile.mkstemp(dir=target.parent, prefix=target.name + ".", suffix=".tmp")
    try:
        with os.fdopen(descriptor, "wb") as stream:
            stream.write(data)
        if target.exists():
            shutil.copymode(target, temporary)
        else:
            os.chmod(temporary, NEW_FILE_MODE)
        os.replace(temporary, target)
    except BaseException:
        try:
            os.unlink(temporary)
        except OSError:
            pass
        raise


def apply_plan(plan: Plan, dry_run: bool = False) -> list[Change]:
    """Does the `new`, `update` and `delete` of the plan and returns them. A plan with a conflict writes nothing at all, and so does a
    target that now leaves the content root (checked for every change before the first write). `dry_run` checks and writes nothing."""
    conflicts = plan.conflicts
    if conflicts:
        listed = ", ".join(change.path for change in conflicts)
        raise ApplyError(f"{len(conflicts)} conflicts, nothing is written: {listed}")
    root = plan.app_root.content_root
    todo = [change for change in plan.changes if change.verdict in (NEW, UPDATE, DELETE)]
    for change in todo:
        blocked = _blocked(root, root / change.path)
        if blocked:
            raise ApplyError(f"{change.path}: {blocked}; nothing is written")
    if not dry_run:
        for change in todo:
            target = root / change.path
            if change.verdict == DELETE:
                target.unlink()
            else:
                assert change.data is not None
                write_atomically(target, change.data)
    return todo


# ---- the command --------------------------------------------------------------------------------------------------------------


def engine_content_version(engine_root: Path) -> int:
    """`kContentVersion` of the engine this tool lives in; ApplyError when the header or the number is not there."""
    header = engine_root / CONTENT_VERSION_HEADER
    try:
        text = header.read_text(encoding="utf-8")
    except OSError as error:
        raise ApplyError(f"cannot read the engine's content version from {header}: {error.strerror or error}") from None
    match = CONTENT_VERSION_PATTERN.search(text)
    if not match:
        raise ApplyError(f"{header} has no `kContentVersion = <number>;`: the tool cannot tell the engine's content format")
    return int(match.group(1))


def migrate_files(files: dict[str, bytes], engine_root: Path) -> tuple[dict[str, bytes], list[str]]:
    """`files` with the `*.xml` ones brought to the engine's content version, and the lines migrate.py printed about it. The files are
    migrated in a temporary folder that keeps their paths (migrate.py finds content files by their place under a root), never in the
    checkout, which `migrate.py --root` would rewrite beyond what the package brings. ApplyError when migrate.py fails."""
    xml = {path: data for path, data in files.items() if path.endswith(".xml")}
    if not xml:
        return files, []
    tool = engine_root / MIGRATE_TOOL
    if not tool.is_file():
        raise ApplyError(f"{tool} is not there: the tool needs the engine's migrate.py beside it")
    with tempfile.TemporaryDirectory(prefix="webedit-migrate-") as folder:
        stage = Path(folder)
        for path, data in xml.items():
            target = stage / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        try:
            done = subprocess.run([sys.executable, str(tool), "--root", str(stage)], capture_output=True, text=True, encoding="utf-8",
                                  errors="replace", timeout=MIGRATE_TIMEOUT_SECONDS)
        except subprocess.TimeoutExpired:
            raise ApplyError(f"migrate.py did not end in {MIGRATE_TIMEOUT_SECONDS} s, and its first run compiles BagiMigrate: build that first "
                             "(cmake --build <build folder> --target BagiMigrate), then run this again") from None
        except OSError as error:
            raise ApplyError(f"migrate.py cannot be run: {error}") from None
        if done.returncode != 0:
            raise ApplyError(f"migrate.py failed (exit {done.returncode}):\n{(done.stderr + done.stdout).strip()}")
        migrated = {**files, **{path: (stage / path).read_bytes() for path in xml}}
    # The closing line only counts files; the report has its own summary
    lines = [line for line in done.stdout.splitlines() if line.strip() and not line.startswith("migrate:")]
    return migrated, lines


def _diff_lines(change: Change) -> list[str]:
    assert change.old is not None and change.data is not None
    if b"\0" in change.old or b"\0" in change.data:
        return [f"Binary file {change.path} differs"]
    before = change.old.decode("utf-8", errors="replace").splitlines(keepends=True)
    after = change.data.decode("utf-8", errors="replace").splitlines(keepends=True)
    lines = []
    for line in difflib.unified_diff(before, after, fromfile=f"a/{change.path}", tofile=f"b/{change.path}"):
        lines.append(line.rstrip("\n") if line.endswith("\n") else line + "\n\\ No newline at end of file")
    return lines


def _summary(plan: Plan, dry_run: bool) -> str:
    counts = Counter(change.verdict for change in plan.changes)
    parts = [f"{counts[verdict]} {verdict}" for verdict in (NEW, UPDATE, DELETE, UNCHANGED, GONE, CONFLICT) if counts[verdict]]
    text = ", ".join(parts) or "no files"
    if plan.conflicts:
        return f"refused: {text}; nothing is written"
    return f"{'dry run, nothing is written' if dry_run else 'applied'}: {text}"


def _report(plan: Plan, notes: list[str], package: Package, engine_version: int, show_diff: bool, dry_run: bool, out) -> None:
    manifest = package.manifest
    page = f", made on {manifest.page}" if manifest.page else ""
    applied_as = f", applied as {plan.app_root.app}" if plan.app_root.app != manifest.app else ""
    print(f"package of {manifest.app}{page}{applied_as}; content root {plan.app_root.content_root}", file=out)
    for warning in plan.warnings:
        print(f"warning: {warning}", file=out)
    if manifest.content_version < engine_version:
        print(f"the page's content version is {manifest.content_version}, the engine's is {engine_version}: the xml files are migrated", file=out)
    for note in notes:
        print(f"migrate: {note}", file=out)
    for change in plan.changes:
        print(f"{change.verdict:<9} {change.path}{': ' + change.reason if change.reason else ''}", file=out)
    if show_diff:
        for change in plan.changes:
            if change.verdict == UPDATE:
                for line in _diff_lines(change):
                    print(line, file=out)
    print(_summary(plan, dry_run), file=out)


def main(argv: Sequence[str] | None = None, engine_root: Path = ENGINE_ROOT, git: GitRunner = run_git) -> int:
    """The command. 0: applied (or a dry run with no conflict); 1: refused, nothing written (conflicts, a page newer than the engine);
    2: the package, the app or an argument is wrong."""
    parser = argparse.ArgumentParser(description="Apply the edits package of a browser editor to a checkout of the app.")
    parser.add_argument("package", help="the zip the editor exported")
    parser.add_argument("--root", default=".", help="the checkout (default: the current folder)")
    parser.add_argument("--content-root", help="the app's content folder, where `config/` and `assets/` are (default: the folder of the "
                                               "CMakeLists.txt that calls be_add_app_executable for the app)")
    parser.add_argument("--as-app", metavar="NAME", help="apply to this app of the checkout in place of the package's, for a prototype that became "
                                                          "an app of its own name")
    parser.add_argument("--dry-run", action="store_true", help="print what would happen and write nothing")
    parser.add_argument("--diff", action="store_true", help="also print the unified diff of every update")
    args = parser.parse_args(argv)  # exit 2 on a wrong argument
    try:
        package = read_package(args.package)
    except PackageError as error:
        print(f"{args.package}: {error}", file=sys.stderr)
        return EXIT_ERROR
    try:
        engine_version = engine_content_version(engine_root)
        if package.manifest.content_version > engine_version:
            print(f"refused: the page's content version is {package.manifest.content_version}, this engine reads {engine_version}: "
                  f"update the engine of this checkout first; nothing is written", file=sys.stderr)
            return EXIT_REFUSED
        app_root = find_app(args.root, args.as_app or package.manifest.app, args.content_root)
        try:
            migrated, notes = migrate_files(package.files, engine_root)
        except ApplyError as error:
            raise ApplyError(f"the files of the package are not migrated, nothing is written: {error}") from None
        plan = plan_changes(replace(package, files=migrated), app_root, git, engine_root,
                            migrate_base=lambda files: migrate_files(files, engine_root)[0])
    except ApplyError as error:
        print(error, file=sys.stderr)
        return EXIT_ERROR
    except OSError as error:  # a file of the checkout that cannot be read
        print(f"cannot access {error.filename}: {error.strerror or error}", file=sys.stderr)
        return EXIT_ERROR
    if plan.conflicts:
        _report(plan, notes, package, engine_version, args.diff, args.dry_run, sys.stdout)
        return EXIT_REFUSED
    try:
        apply_plan(plan, args.dry_run)
    except ApplyError as error:  # a target that leaves the content root since the plan was made
        print(error, file=sys.stderr)
        return EXIT_REFUSED
    except OSError as error:
        print(f"cannot write {error.filename}: {error.strerror or error}", file=sys.stderr)
        return EXIT_ERROR
    _report(plan, notes, package, engine_version, args.diff, args.dry_run, sys.stdout)
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
