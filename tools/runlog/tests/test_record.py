"""record.py: the context of a run, the settings check and the detached send that never waits or raises."""

import json
import os
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

import record  # noqa: E402

NO_STORE = {"TODO_LOGIN_FILE": "/nonexistent/login.json"}


def git(folder, *args):
    subprocess.run(
        ["git", "-c", "user.name=t", "-c", "user.email=t@t", *args],
        cwd=folder,
        check=True,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )


def make_repo(folder, branch="main"):
    folder.mkdir(parents=True)
    git(folder, "init", "-b", branch)
    (folder / "a.txt").write_text("a")
    git(folder, "add", "a.txt")
    git(folder, "commit", "-m", "init")
    return folder


def test_worker_folder_names_the_repository_and_the_worker(tmp_path):
    folder = make_repo(tmp_path / "x" / "BagiEngine.workers" / "w1")
    found = record.context(folder, {})
    assert found["repository"] == "BagiEngine"
    assert found["worker"] == "w1"


def test_main_checkout_has_no_worker(tmp_path):
    folder = make_repo(tmp_path / "x" / "BagiEngine")
    found = record.context(folder, {})
    assert found["repository"] == "BagiEngine"
    assert found["worker"] == ""


def test_a_folder_inside_the_repository_names_the_git_top(tmp_path):
    folder = make_repo(tmp_path / "BagiEngine")
    (folder / "sub").mkdir()
    assert record.context(folder / "sub", {})["repository"] == "BagiEngine"


def test_loop_branch_gives_the_entry_and_the_environment_overrides(tmp_path):
    folder = make_repo(tmp_path / "BagiEngine", branch="todo/bogdanov/macpro/engine-foo")
    assert record.context(folder, {})["entry"] == "engine-foo"
    assert record.context(folder, {"TODO_ENTRY": "other"})["entry"] == "other"


def test_a_plain_branch_has_no_entry_and_a_dirty_tree_is_seen(tmp_path):
    folder = make_repo(tmp_path / "BagiEngine", branch="main")
    clean = record.context(folder, {})
    assert clean["entry"] == "" and clean["dirty"] is False and clean["branch"] == "main"
    assert len(clean["commit"]) == 40
    (folder / "a.txt").write_text("changed")
    assert record.context(folder, {})["dirty"] is True


def test_area_comes_only_from_the_environment(tmp_path):
    folder = make_repo(tmp_path / "BagiEngine")
    assert "area" not in record.context(folder, {})
    assert record.context(folder, {"TODO_RUNS_AREA": "chess"})["area"] == "chess"


def test_a_folder_with_no_repository_still_has_a_context(tmp_path):
    found = record.context(tmp_path, {})
    assert found["repository"] == tmp_path.resolve().name
    assert found["commit"] == "" and found["branch"] == ""


def test_enabled_rules():
    assert record.enabled({})
    assert not record.enabled({"TODO_RUNS": "0"})
    assert not record.enabled({"PYTEST_CURRENT_TEST": "x"})
    assert record.enabled({"PYTEST_CURRENT_TEST": "x", "TODO_RUNS": "1"})
    assert not record.enabled({"PYTEST_CURRENT_TEST": "x", "TODO_RUNS": "0"})


def test_store_settings_in_the_environment(tmp_path):
    assert record.store_configured(tmp_path, {**NO_STORE, "TODO_API_URL": "http://x"})
    assert not record.store_configured(tmp_path, {**NO_STORE, "TODO_API_URL": ""})


def test_store_settings_in_an_env_file_above_the_folder(tmp_path):
    deep = tmp_path / "a" / "b"
    deep.mkdir(parents=True)
    (tmp_path / ".env").write_text("TODO_API_TOKEN=t\nTODO_API_URL=http://x\n")
    assert record.store_configured(deep, NO_STORE)


def test_an_env_file_without_the_url_is_no_settings(tmp_path):
    (tmp_path / ".env").write_text("TODO_API_TOKEN=t\n# TODO_API_URL=http://x\n")
    assert not record.store_configured(tmp_path, NO_STORE)


def test_store_settings_in_the_login_file(tmp_path):
    login = tmp_path / "login.json"
    login.write_text("{}")
    assert record.store_configured(tmp_path, {"TODO_LOGIN_FILE": str(login)})


def test_store_settings_in_the_login_file_under_xdg_config_home(tmp_path):
    login = tmp_path / "bagitodo" / "login.json"
    login.parent.mkdir()
    login.write_text("{}")
    assert record.store_configured(tmp_path, {"XDG_CONFIG_HOME": str(tmp_path)})
    assert not record.store_configured(tmp_path, {"XDG_CONFIG_HOME": str(tmp_path / "other")})


def test_make_run_fields_and_limits():
    ctx = {"repository": "R", "commit": "c", "dirty": False, "branch": "", "machine": "m", "worker": "", "entry": ""}
    items = [{"name": "n" * 900, "durationMs": 5, "result": "passed"}]
    run = record.make_run("build", "c" * 2000, 1_700_000_000, 1.2345, "passed", {"passed": 3}, items, ctx)
    assert run["uid"].startswith("runlog-20231114T221320Z-") and len(run["uid"].split("-")[-1]) == 12
    assert run["kind"] == "build" and run["durationMs"] == 1234
    assert len(run["command"]) == record.MAX_COMMAND
    assert len(run["items"][0]["name"]) == record.MAX_ITEM_NAME
    assert (run["passed"], run["failed"], run["skipped"]) == (3, 0, 0)
    assert run["startedAt"][-6] in "+-"
    assert run["repository"] == "R" and run["dirty"] is False
    assert "worker" not in run and "entry" not in run


def test_make_run_keeps_the_slowest_items_in_order(monkeypatch):
    monkeypatch.setattr(record, "MAX_ITEMS", 3)
    items = [{"name": f"i{k}", "durationMs": d, "result": "passed"} for k, d in enumerate([5, 1, 9, 2, 7])]
    run = record.make_run("test", "c", 0, 0, "passed", {}, items, {})
    assert [item["name"] for item in run["items"]] == ["i0", "i2", "i4"]


class Spawn:
    def __init__(self, error=None):
        self.calls = []
        self.error = error

    def __call__(self, args, **kwargs):
        if self.error:
            raise self.error
        self.calls.append((args, kwargs))


RUN = {"uid": "runlog-x", "kind": "build"}


def test_send_starts_one_detached_helper_that_owns_the_file(tmp_path):
    spawn = Spawn()
    assert record.send(RUN, tmp_path, spawn, {"TODO_API_URL": "http://x"}) == "queued"
    ((args, kwargs),) = spawn.calls
    assert args[-2] == "--helper" and Path(args[-1]).is_file()
    assert json.loads(Path(args[-1]).read_text()) == RUN
    for stream in ("stdin", "stdout", "stderr"):
        assert kwargs[stream] == subprocess.DEVNULL
    if os.name == "nt":
        assert kwargs["creationflags"] & subprocess.CREATE_NO_WINDOW
        assert not kwargs["creationflags"] & subprocess.DETACHED_PROCESS
    else:
        assert kwargs["start_new_session"] is True
    os.unlink(args[-1])


def test_send_does_nothing_without_settings_or_when_off(tmp_path):
    spawn = Spawn()
    assert record.send(RUN, tmp_path, spawn, NO_STORE) == "no store settings"
    assert record.send(RUN, tmp_path, spawn, {"TODO_API_URL": "http://x", "TODO_RUNS": "0"}) == "off"
    assert spawn.calls == []


def test_a_spawn_that_raises_is_swallowed_and_leaves_no_file(tmp_path, monkeypatch):
    made = []
    real = record.tempfile.mkstemp

    def mkstemp(*args, **kwargs):
        handle, path = real(*args, **kwargs)
        made.append(path)
        return handle, path

    monkeypatch.setattr(record.tempfile, "mkstemp", mkstemp)
    answer = record.send(RUN, tmp_path, Spawn(OSError("no")), {"TODO_API_URL": "http://x"})
    assert answer.startswith("not sent") and "OSError" in answer
    assert made and not Path(made[0]).exists()


def test_the_helper_runs_the_cli_and_deletes_the_file(tmp_path, monkeypatch):
    path = tmp_path / "run.json"
    path.write_text("{}")
    seen = []
    monkeypatch.setattr(record.subprocess, "run", lambda args, **kwargs: seen.append(args))
    assert record.run_helper(["--helper", str(path)]) == 0
    assert seen[0][-6:] == ["--actor", "runlog", "runs", "put", "--file", str(path)]
    assert not path.exists()
