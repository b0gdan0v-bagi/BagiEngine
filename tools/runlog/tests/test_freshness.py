"""The build stamp on a git repository in a temp folder, built by a fake cmake: when a test run is of other sources."""

import json
import os
import shutil
import stat
import subprocess
import sys
from pathlib import Path

import pytest

ENGINE = Path(__file__).resolve().parents[3]

sys.path.insert(0, str(ENGINE / "tools" / "runlog"))
sys.path.insert(0, str(ENGINE / "CI" / "scripts"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import baseline_cache  # noqa: E402
import freshness  # noqa: E402
import runlog  # noqa: E402
from junit_fixture import JUNIT  # noqa: E402

pytestmark = pytest.mark.skipif(os.name == "nt" or shutil.which("git") is None, reason="needs git and POSIX fake tools")

FAKE_CMAKE = """#!{python}
import os, sys
from pathlib import Path
args = sys.argv[1:]
preset = args[args.index("--preset") + 1]
Path("build", preset).mkdir(parents=True, exist_ok=True)
Path("build", preset, "CMakeCache.txt").write_text("")
sys.exit(0 if args[0] == "--preset" else int(os.environ.get("FAKE_BUILD_RC", "0")))
"""

FAKE_CTEST = """#!{python}
import os, sys
from pathlib import Path
Path(sys.argv[sys.argv.index("--output-junit") + 1]).write_text(Path(os.environ["FAKE_JUNIT"]).read_text())
"""


def git(root, *args):
    return subprocess.run(["git", "-C", str(root), *args], check=True, capture_output=True, text=True).stdout.strip()


def init(root):
    root.mkdir()
    git(root, "init", "-q", "-b", "main")
    git(root, "config", "user.email", "test@example.com")
    git(root, "config", "user.name", "test")


def write(root, name, text):
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


def commit(root, message="change"):
    git(root, "add", "-A")
    git(root, "commit", "-q", "-m", message)


@pytest.fixture
def repo(tmp_path, monkeypatch):
    tools, root = tmp_path / "tools", tmp_path / "BagiEngine"
    tools.mkdir()
    for name, text in (("cmake", FAKE_CMAKE), ("ctest", FAKE_CTEST)):
        path = tools / name
        path.write_text(text.format(python=sys.executable))
        path.chmod(path.stat().st_mode | stat.S_IEXEC)
    init(root)
    write(root, ".gitignore", "build/\n")
    write(root, "src/a.cpp", "one\n")
    commit(root, "one")
    (tmp_path / "junit.xml").write_text(JUNIT)
    monkeypatch.chdir(root)
    monkeypatch.setenv("PATH", f"{tools}{os.pathsep}{os.environ['PATH']}")
    monkeypatch.setenv("FAKE_JUNIT", str(tmp_path / "junit.xml"))
    monkeypatch.setenv("TODO_RUNS", "0")
    monkeypatch.setenv("TODO_LOGIN_FILE", str(tmp_path / "no-login.json"))
    for name in ("FAKE_BUILD_RC", "TODO_API_URL", "CCACHE_STATSLOG"):
        monkeypatch.delenv(name, raising=False)
    return root


def build(*args, extra=()):
    argv = ["build", "--preset", "p", *args]
    return runlog.main(argv + (["--", *extra] if extra else []))


def run_tests(repo, *where):
    out = repo / "build" / "run.json"
    assert runlog.main(["test", *(where or ("--preset", "p")), "--save-json", str(out)]) == 0
    return json.loads(out.read_text())


def stale(repo):
    return freshness.stale_reason(repo / "build" / "p", repo)


def put(repo, tmp_path, preset="p"):
    names = tmp_path / "names.txt"
    names.write_text("")
    return baseline_cache.main(["put", "--root", str(repo), "--preset", preset, "--file", str(names)])


@pytest.mark.parametrize("how", ["commit", "checkout"])
def test_a_run_after_a_change_of_sources_with_no_build_records_no_cases_and_is_no_baseline(repo, tmp_path, capfd, how):
    write(repo, "src/a.cpp", "two\n")
    commit(repo, "two")
    if how == "commit":
        git(repo, "checkout", "-q", "HEAD~1")
        build()
        git(repo, "checkout", "-q", "main")
    else:
        build()
        git(repo, "checkout", "-q", "HEAD~1")
    capfd.readouterr()

    run = run_tests(repo)

    assert run["command"] == "test p stale=1" and run["items"] == []
    assert (run["passed"], run["failed"]) == (0, 0)
    assert "stale executables" in capfd.readouterr().err
    assert put(repo, tmp_path) == baseline_cache.EXIT_REFUSED
    assert put(repo, tmp_path, "p-all") == baseline_cache.EXIT_REFUSED


def test_a_commit_of_what_was_built_is_fresh(repo, tmp_path):
    write(repo, "src/a.cpp", "two\n")
    write(repo, "src/new.h", "new\n")
    build()
    commit(repo)

    assert run_tests(repo)["items"]
    assert put(repo, tmp_path) == 0


def test_a_change_of_docs_content_and_tool_scripts_is_not_stale(repo):
    build()
    for name in ("docs/a.md", "config/SceneConfig.xml", "tools/x.py", "CI/meta_generator/tests/test_x.py"):
        write(repo, name, "text\n")
    assert stale(repo) is None
    commit(repo)
    assert stale(repo) is None


@pytest.mark.parametrize(
    "name", ["src/b.cpp", "cmake/x.cmake", "src/CMakeLists.txt", "config/shaders/x.slang", "CI/meta_generator/templates/x.j2"]
)
def test_a_new_build_input_is_stale_before_and_after_its_commit(repo, name):
    build()
    write(repo, name, "text\n")
    assert stale(repo)
    commit(repo)
    assert stale(repo)


def test_a_deleted_source_is_stale(repo):
    build()
    (repo / "src" / "a.cpp").unlink()
    assert stale(repo)


def test_a_source_of_a_checked_out_submodule_counts(repo, tmp_path):
    other = tmp_path / "library"
    init(other)
    write(other, "lib.c", "one\n")
    commit(other)
    git(repo, "-c", "protocol.file.allow=always", "submodule", "add", "-q", str(other), "external/library")
    commit(repo)
    build()
    assert stale(repo) is None

    write(repo, "external/library/lib.c", "two\n")
    assert stale(repo)


def test_a_failed_build_is_stale(repo, monkeypatch):
    build()
    monkeypatch.setenv("FAKE_BUILD_RC", "1")
    assert build() == 1
    assert stale(repo) == "its last build failed"


def test_a_target_not_rebuilt_after_a_change_stays_behind(repo):
    build("--target", "A", "B")
    build("--target", "C")
    assert stale(repo) is None

    write(repo, "src/a.cpp", "two\n")
    build("--target", "A")
    assert stale(repo) == "not rebuilt since the sources changed: B C"
    build(extra=["--target", "B"])
    assert stale(repo).endswith(": C")
    build("--target", "C")
    assert stale(repo) is None


@pytest.mark.parametrize("args", [(), ("--clean-first", "--target", "A"), ("--target", "all")])
def test_a_build_of_everything_or_a_clean_one_clears_the_targets_behind(repo, args):
    build("--target", "A", "B")
    write(repo, "src/a.cpp", "two\n")
    build("--target", "A")
    assert stale(repo)

    build(*args)

    assert stale(repo) is None


def test_clean_alone_leaves_no_stamp(repo):
    build()
    build("--target", "clean")
    assert not (repo / "build" / "p" / freshness.STAMP_NAME).exists()


@pytest.mark.parametrize(
    "where", [("--preset", "p-all"), ("--preset", "p-fast"), ("--preset", "p-smoke"), ("--preset", "p-scenarios"), ("--test-dir", "build/p")]
)
def test_every_way_to_name_the_folder_finds_its_stamp(repo, where):
    build()
    write(repo, "src/a.cpp", "two\n")
    assert run_tests(repo, *where)["command"].endswith(" stale=1")


def test_put_refuses_a_cmake_folder_without_a_stamp_and_takes_a_root_without_one(repo, tmp_path):
    assert put(repo, tmp_path) == 0
    write(repo, "build/p/CMakeCache.txt", "")
    assert put(repo, tmp_path) == baseline_cache.EXIT_REFUSED
    build()
    assert put(repo, tmp_path) == 0


def test_a_test_dir_of_another_checkout_is_judged_by_that_checkouts_sources(repo, tmp_path, monkeypatch):
    other = tmp_path / "Other"
    init(other)
    write(other, ".gitignore", "build/\n")
    write(other, "src/a.cpp", "another\n")
    commit(other, "one")
    monkeypatch.chdir(other)
    build()
    monkeypatch.chdir(repo)
    (repo / "build").mkdir()

    run = run_tests(repo, "--test-dir", str(other / "build" / "p"))

    assert run["items"] and "stale" not in run["command"]
