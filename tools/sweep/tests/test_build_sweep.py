"""build_sweep.py on a temporary tree of fake checkouts: discovery, the stale rules, the keep order, the report."""

import json
import os
import platform
import subprocess
import sys
import time
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

import build_sweep as bs  # noqa: E402

DAY = 86400
NOW = time.time()
PRESETS = {
    "version": 6,
    "configurePresets": [
        {"name": "base", "hidden": True, "binaryDir": "${sourceDir}/build/${presetName}"},
        {"name": "macos-debug", "inherits": ["base"]},
        {"name": "macos-asan", "inherits": ["base"]},
    ],
}


@pytest.fixture(autouse=True)
def pinned_host(monkeypatch, tmp_path: Path):
    monkeypatch.setattr(platform, "system", lambda: "Darwin")
    monkeypatch.setattr(bs, "read_processes", lambda: [])
    monkeypatch.setenv("HOME", str(tmp_path / "home"))
    monkeypatch.setenv("USERPROFILE", str(tmp_path / "home"))
    monkeypatch.setenv(bs.ALLTESTS_HOME_ENV, str(tmp_path / "alltests"))
    (tmp_path / "home").mkdir()


def make_checkout(folder: Path) -> Path:
    folder.mkdir(parents=True)
    (folder / "CMakePresets.json").write_text(json.dumps(PRESETS))
    return folder


def make_build(checkout: Path, name: str, age_days: float = 0, cache_extra: str = "", home: Path | None = None) -> Path:
    """A build folder with a CMakeCache.txt whose newest file is age_days old."""
    folder = checkout / "build" / name
    folder.mkdir(parents=True)
    cache = folder / "CMakeCache.txt"
    cache.write_text(f"CMAKE_HOME_DIRECTORY:INTERNAL={home or checkout}\n{cache_extra}")
    age(folder, age_days)
    return folder


def age(folder: Path, days: float) -> None:
    stamp = NOW - days * DAY
    for item in [folder, *folder.rglob("*")]:
        os.utime(item, (stamp, stamp))


def entry_of(checkout: Path, name: str) -> bs.Entry:
    folder = bs.Checkout(checkout.resolve(), bs.KIND_MAIN)
    return next(entry for entry in bs.scan_checkout(folder) if entry.name == name)


def verdict(checkout: Path, name: str, days: int = 14, default: str | None = "macos-debug", processes=()) -> bs.Verdict:
    busy = bs.Busy(list(processes))
    return bs.classify(entry_of(checkout, name), NOW, days, default, busy)


def test_default_preset_is_kept_at_any_age_and_old_or_recent_others_follow_the_age(tmp_path: Path):
    checkout = make_checkout(tmp_path / "Engine")
    make_build(checkout, "macos-debug", age_days=90)
    make_build(checkout, "macos-asan", age_days=40)
    make_build(checkout, "web-release", age_days=2)
    assert bs.default_for(bs.Checkout(checkout.resolve(), bs.KIND_MAIN)) == "macos-debug"
    assert verdict(checkout, "macos-debug") == bs.Verdict(bs.KEEP, "default preset")
    assert verdict(checkout, "macos-asan") == bs.Verdict(bs.REMOVE, "unused 40 days")
    assert verdict(checkout, "web-release").action == bs.KEEP and "recent" in verdict(checkout, "web-release").reason


def test_a_copied_or_missing_source_folder_is_stale_even_when_recent_and_default(tmp_path: Path):
    checkout = make_checkout(tmp_path / "Engine")
    other = make_checkout(tmp_path / "Other")
    make_build(checkout, "macos-debug", home=other)
    make_build(checkout, "macos-asan", home=tmp_path / "gone")
    copied = verdict(checkout, "macos-debug")
    assert copied.action == bs.REMOVE and str(other) in copied.reason
    missing = verdict(checkout, "macos-asan")
    assert missing.action == bs.REMOVE and str(tmp_path / "gone") in missing.reason


def test_a_missing_absolute_path_of_the_cache_is_stale_and_a_relative_compiler_is_not(tmp_path: Path):
    checkout = make_checkout(tmp_path / "Engine")
    toolchain = tmp_path / "emsdk" / "toolchain.cmake"
    make_build(checkout, "web-release", cache_extra=f"CMAKE_TOOLCHAIN_FILE:FILEPATH={toolchain}\n")
    make_build(checkout, "macos-asan", cache_extra="CMAKE_CXX_COMPILER:FILEPATH=clang++\nCMAKE_C_COMPILER:FILEPATH=\n")
    stale = verdict(checkout, "web-release")
    assert stale.action == bs.REMOVE and str(toolchain) in stale.reason
    assert verdict(checkout, "macos-asan").action == bs.KEEP


def test_an_existing_toolchain_file_keeps_the_folder(tmp_path: Path):
    checkout = make_checkout(tmp_path / "Engine")
    toolchain = tmp_path / "toolchain.cmake"
    toolchain.write_text("")
    make_build(checkout, "web-release", cache_extra=f"CMAKE_TOOLCHAIN_FILE:FILEPATH={toolchain}\n")
    assert entry_of(checkout, "web-release").stale is None


def test_the_first_configures_toolchain_include_and_compiler_files_are_checked(tmp_path: Path):
    checkout = make_checkout(tmp_path / "Engine")
    first = make_build(checkout, "web-release")
    (first / "CMakeFiles" / "3.31.0").mkdir(parents=True)
    gone = tmp_path / "external" / "emsdk" / "Emscripten.cmake"
    (first / "CMakeFiles" / "3.31.0" / "CMakeSystem.cmake").write_text(f'set(CMAKE_SYSTEM "x")\ninclude("{gone}")\n')
    second = make_build(checkout, "macos-asan")
    (second / "CMakeFiles" / "3.31.0").mkdir(parents=True)
    compiler = tmp_path / "bin" / "clang++"
    (second / "CMakeFiles" / "3.31.0" / "CMakeCXXCompiler.cmake").write_text(
        f'set(CMAKE_CXX_COMPILER "{compiler}")\nset(CMAKE_CXX_COMPILER_ID "Clang")\nset(CMAKE_C_COMPILER "cc")\n'
    )
    assert str(gone) in verdict(checkout, "web-release").reason
    assert str(compiler) in verdict(checkout, "macos-asan").reason
    compiler.parent.mkdir()
    compiler.write_text("")
    assert entry_of(checkout, "macos-asan").stale is None


def test_a_folder_without_a_cache_is_other_and_never_removed(tmp_path: Path):
    checkout = make_checkout(tmp_path / "Engine")
    (checkout / "build" / "web-venv").mkdir(parents=True)
    age(checkout / "build" / "web-venv", 400)
    entry = entry_of(checkout, "web-venv")
    assert entry.type == bs.TYPE_OTHER
    assert bs.classify(entry, NOW, 14, None, bs.Busy([])).action == bs.KEEP


def test_a_cache_directly_in_build_is_the_pseudo_entry_and_counts_only_the_cmake_files(tmp_path: Path):
    checkout = make_checkout(tmp_path / "Engine")
    build = checkout / "build"
    (build / "CMakeFiles").mkdir(parents=True)
    (build / "CMakeCache.txt").write_text(f"CMAKE_HOME_DIRECTORY:INTERNAL={checkout}\n")
    (build / "build.ninja").write_text("x" * 100000)
    (build / "web-venv").mkdir()
    (build / "web-venv" / "big").write_bytes(b"x" * 5_000_000)
    age(build, 30)
    entry = entry_of(checkout, bs.PSEUDO_NAME)
    assert entry.type == bs.TYPE_PSEUDO
    assert entry.size < 1_000_000
    assert bs.classify(entry, NOW, 14, "macos-debug", bs.Busy([])) == bs.Verdict(bs.REMOVE, "unused 30 days")


def test_a_process_in_a_build_folder_or_on_its_command_line_keeps_it(tmp_path: Path):
    checkout = make_checkout(tmp_path / "Engine")
    folder = make_build(checkout, "macos-asan", age_days=60)
    make_build(checkout, "macos-asan-dev", age_days=60)
    cwd = bs.Process(90001, 1, "/bin/zsh", str((folder / "bin").resolve()))
    command = bs.Process(90002, 1, f"{folder.resolve()}/bin/Tests --gtest_filter=*")
    assert verdict(checkout, "macos-asan", processes=[cwd]).reason.startswith("in use by 90001")
    assert verdict(checkout, "macos-asan", processes=[command]).reason.startswith("in use by 90002")
    assert verdict(checkout, "macos-asan-dev", processes=[command]).action == bs.REMOVE  # a name that only starts the same


def test_the_sweeper_and_its_ancestors_do_not_count_as_users(tmp_path: Path):
    checkout = make_checkout(tmp_path / "Engine")
    folder = make_build(checkout, "macos-asan", age_days=60)
    me = bs.Process(os.getpid(), 90010, "python3 build_sweep.py", str(folder.resolve()))
    shell = bs.Process(90010, 1, "zsh", str(folder.resolve()))
    assert verdict(checkout, "macos-asan", processes=[me, shell]).action == bs.REMOVE


def test_a_process_in_a_worker_folder_keeps_every_folder_of_that_worker(tmp_path: Path):
    worker = make_checkout(tmp_path / "Engine.workers" / "w1")
    make_build(worker, "macos-asan", age_days=60)
    (worker / "src").mkdir()
    session = bs.Process(90003, 1, "claude", str((worker / "src").resolve()))
    checkout = bs.Checkout(worker.resolve(), bs.KIND_WORKER, worker.resolve())
    entry = next(e for e in bs.scan_checkout(checkout) if e.name == "macos-asan")
    kept = bs.classify(entry, NOW, 14, "macos-debug", bs.Busy([session]))
    assert kept.action == bs.KEEP and kept.reason.startswith("session of w1")
    assert bs.classify(entry, NOW, 14, "macos-debug", bs.Busy([])).action == bs.REMOVE
    # a main checkout has no session rule
    main = bs.Checkout(worker.resolve(), bs.KIND_MAIN)
    entry = next(e for e in bs.scan_checkout(main) if e.name == "macos-asan")
    assert bs.classify(entry, NOW, 14, "macos-debug", bs.Busy([session])).action == bs.REMOVE


def test_stale_wins_over_the_session_and_the_default(tmp_path: Path):
    worker = make_checkout(tmp_path / "Engine.workers" / "w1")
    make_build(worker, "macos-debug", home=tmp_path / "gone")
    session = bs.Process(90003, 1, "claude", str(worker.resolve()))
    entry = next(e for e in bs.scan_checkout(bs.Checkout(worker.resolve(), bs.KIND_WORKER, worker.resolve())) if e.name == "macos-debug")
    assert bs.classify(entry, NOW, 14, "macos-debug", bs.Busy([session])).action == bs.REMOVE


def test_discovery_finds_mains_workers_and_the_engine_of_a_game(tmp_path: Path):
    develop = tmp_path / "Develop"
    engine = make_checkout(develop / "BagiEngine")
    game = make_checkout(develop / "BagiGame")
    make_checkout(game / "engine")
    worker = make_checkout(develop / "BagiGame.workers" / "w1")
    make_checkout(worker / "engine")
    make_checkout(develop / "BagiEngine.workers" / "w2")
    (develop / "notes").mkdir()
    alltests = tmp_path / "alltests"
    make_checkout(alltests / "BagiEngine" / "worktree")
    found = {checkout.path: checkout for checkout in bs.find_checkouts([develop], alltests)}
    kinds = {path.relative_to(tmp_path.resolve()).as_posix(): checkout.kind for path, checkout in found.items()}
    assert kinds == {
        "Develop/BagiEngine": bs.KIND_MAIN,
        "Develop/BagiGame": bs.KIND_MAIN,
        "Develop/BagiGame/engine": bs.KIND_ENGINE,
        "Develop/BagiGame.workers/w1": bs.KIND_WORKER,
        "Develop/BagiGame.workers/w1/engine": bs.KIND_ENGINE,
        "Develop/BagiEngine.workers/w2": bs.KIND_WORKER,
        "alltests/BagiEngine/worktree": bs.KIND_ALLTESTS,
    }
    assert found[worker.resolve() / "engine"].session_root == worker.resolve()
    assert found[game.resolve() / "engine"].session_root is None
    assert engine.resolve() in found


def test_discovery_deduplicates_a_folder_given_twice(tmp_path: Path):
    develop = tmp_path / "Develop"
    make_checkout(develop / "BagiEngine")
    found = bs.find_checkouts([develop, develop, develop / "."], tmp_path / "none")
    assert len(found) == 1


def test_a_hard_link_counts_once_and_a_symlink_is_not_followed(tmp_path: Path):
    one = tmp_path / "one"
    one.mkdir()
    (one / "a").write_bytes(b"x" * 1_000_000)
    os.link(one / "a", one / "b")
    assert 1_000_000 <= bs.disk_usage(one) < 1_500_000
    big = tmp_path / "big"
    big.mkdir()
    (big / "file").write_bytes(b"x" * 2_000_000)
    two = tmp_path / "two"
    two.mkdir()
    (two / "link").symlink_to(big, target_is_directory=True)
    assert bs.disk_usage(two) < 100_000


def test_last_use_takes_the_newest_marker_and_the_entries_of_bin(tmp_path: Path):
    checkout = make_checkout(tmp_path / "Engine")
    folder = make_build(checkout, "macos-debug", age_days=40)
    (folder / "bin").mkdir()
    (folder / "bin" / "Game").write_text("")
    stamp = NOW - 3 * DAY
    os.utime(folder / "bin" / "Game", (stamp, stamp))
    os.utime(folder / "bin", (NOW - 50 * DAY,) * 2)
    os.utime(folder, (NOW - 40 * DAY,) * 2)
    assert bs.last_use(folder) == pytest.approx(stamp, abs=1)


def test_read_cache_skips_comments_and_keeps_values_with_equals(tmp_path: Path):
    cache = tmp_path / "CMakeCache.txt"
    cache.write_text("# c\n//doc\nA:STRING=1\nB:INTERNAL=x=y\n\nnoequals\n")
    assert bs.read_cache(cache) == {"A": "1", "B": "x=y"}
    assert bs.read_cache(tmp_path / "missing") == {}


def run_main(tmp_path: Path, capsys, *args: str) -> tuple[int, str]:
    code = bs.main(["--scan", str(tmp_path / "Develop"), *args])
    return code, capsys.readouterr().out


def test_the_json_report_has_the_folders_the_verdicts_and_the_sum(tmp_path: Path, capsys):
    checkout = make_checkout(tmp_path / "Develop" / "BagiEngine")
    make_build(checkout, "macos-debug", age_days=90)
    make_build(checkout, "macos-asan", age_days=40)
    make_build(checkout, "web-release", age_days=1)
    (checkout / "build" / "web-venv").mkdir()
    code, out = run_main(tmp_path, capsys, "--json")
    report = json.loads(out)
    assert code == 0 and report["mode"] == "dry-run" and report["days"] == 14
    (item,) = report["checkouts"]
    assert item["kind"] == bs.KIND_MAIN and item["default_preset"] == "macos-debug"
    rows = {folder["name"]: folder for folder in item["folders"]}
    assert {name: row["action"] for name, row in rows.items()} == {
        "macos-debug": "keep", "macos-asan": "remove", "web-release": "keep", "web-venv": "keep"
    }
    assert rows["web-venv"]["type"] == bs.TYPE_OTHER and rows["macos-asan"]["age_days"] == 40
    assert report["would_free"] == rows["macos-asan"]["size"] and report["would_free_folders"] == 1
    assert report["read_only"] == []


def test_the_text_report_ends_with_the_sum_and_lists_the_caches_read_only(tmp_path: Path, capsys):
    checkout = make_checkout(tmp_path / "Develop" / "BagiEngine")
    make_build(checkout, "macos-asan", age_days=40)
    ci = tmp_path / "home" / bs.CI_HOME / "Repo-1"
    ci.mkdir(parents=True)
    (ci / "data").write_bytes(b"x" * 10000)
    code, out = run_main(tmp_path, capsys)
    lines = out.splitlines()
    assert code == 0
    assert any(line.startswith("  macos-asan") and "remove: unused 40 days" in line for line in lines)
    assert any(line.startswith("would free ") and line.endswith("in 1 folders") for line in lines)
    assert any("Repo-1" in line for line in lines[lines.index("not touched (size only):"):])


def snapshot(root: Path) -> dict[str, tuple[int, float]]:
    return {str(p): (p.lstat().st_size, p.lstat().st_mtime) for p in [root, *root.rglob("*")]}


def test_a_dry_run_changes_nothing(tmp_path: Path, capsys):
    checkout = make_checkout(tmp_path / "Develop" / "BagiEngine")
    make_build(checkout, "macos-asan", age_days=40)
    make_build(checkout, "web-release", age_days=1, home=tmp_path / "gone")
    before = snapshot(tmp_path / "Develop")
    code, _ = run_main(tmp_path, capsys, "--dry-run")
    assert code == 0 and snapshot(tmp_path / "Develop") == before


def test_apply_is_refused_for_now_and_with_dry_run(tmp_path: Path, capsys):
    assert bs.main(["--scan", str(tmp_path), "--apply"]) == bs.EXIT_REFUSED
    assert "not implemented" in capsys.readouterr().err
    assert bs.main(["--scan", str(tmp_path), "--apply", "--dry-run"]) == bs.EXIT_REFUSED
    assert "exclude each other" in capsys.readouterr().err


def test_a_linked_worktree_outside_the_scanned_folders_is_found_and_the_alltests_one_is_named(tmp_path: Path):
    main = make_checkout(tmp_path / "Develop" / "BagiEngine")
    git = ["git", "-C", str(main), "-c", "user.name=t", "-c", "user.email=t@example.invalid"]
    subprocess.run([*git, "init", "-q"], check=True)
    subprocess.run([*git, "add", "."], check=True)
    subprocess.run([*git, "commit", "-q", "-m", "x"], check=True)
    elsewhere = tmp_path / "elsewhere" / "wt"
    in_alltests = tmp_path / "alltests" / "BagiEngine" / "worktree"
    subprocess.run([*git, "worktree", "add", "-q", "--detach", str(elsewhere)], check=True)
    subprocess.run([*git, "worktree", "add", "-q", "--detach", str(in_alltests)], check=True)
    found = {checkout.path: checkout.kind for checkout in bs.find_checkouts([tmp_path / "Develop"], tmp_path / "alltests")}
    assert found[elsewhere.resolve()] == bs.KIND_WORKER
    assert found[in_alltests.resolve()] == bs.KIND_ALLTESTS
