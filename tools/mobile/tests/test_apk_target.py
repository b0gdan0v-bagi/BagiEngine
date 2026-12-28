"""Tests of tools/mobile/apk_target.py without an SDK, a build or a site. Run: .venv/bin/python -m pytest tools/mobile/tests"""

import functools
import json
import os
import re
import subprocess
import sys
import zipfile
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import android_notices  # noqa: E402
import apk_target  # noqa: E402
import bagi_process  # noqa: E402
import publish_gate  # noqa: E402

SECRET = "s3cret-password"


def git(repo: Path, *args: str) -> str:
    return subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True, check=True).stdout.strip()


@pytest.fixture
def repo(tmp_path: Path) -> Path:
    root = tmp_path / "game"
    root.mkdir()
    git(root, "init", "-q", "-b", "main")
    for number in range(3):
        (root / "file.txt").write_text(str(number), encoding="utf-8")
        git(root, "add", "file.txt")
        git(root, "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", f"commit {number}")
    return root


def write_env(folder: Path, lines: list[str]) -> None:
    (folder / ".env").write_text("\n".join(lines) + "\n", encoding="utf-8")


def test_the_key_comes_from_the_env_file_relative_to_the_checkout(tmp_path: Path) -> None:
    (tmp_path / "keys").mkdir()
    (tmp_path / "keys" / "game.jks").write_bytes(b"key")
    write_env(tmp_path, ["BAGI_APK_KEYSTORE=keys/game.jks", "BAGI_APK_KEY_ALIAS=game", f"BAGI_APK_STORE_PASSWORD='{SECRET}'"])
    secrets = apk_target.read_secrets(tmp_path, environ={})
    assert secrets.keystore == tmp_path / "keys" / "game.jks"
    assert (secrets.alias, secrets.store_password, secrets.key_password) == ("game", SECRET, SECRET)


def test_the_environment_wins_over_the_file(tmp_path: Path) -> None:
    (tmp_path / "a.jks").write_bytes(b"key")
    write_env(tmp_path, ["BAGI_APK_KEYSTORE=a.jks", "BAGI_APK_KEY_ALIAS=file", "BAGI_APK_STORE_PASSWORD=file"])
    secrets = apk_target.read_secrets(tmp_path, environ={"BAGI_APK_KEY_ALIAS": "env", "BAGI_APK_KEY_PASSWORD": "key"})
    assert (secrets.alias, secrets.store_password, secrets.key_password) == ("env", "file", "key")


def test_a_missing_key_names_what_and_where_but_no_value(tmp_path: Path) -> None:
    write_env(tmp_path, [f"BAGI_APK_STORE_PASSWORD={SECRET}"])
    with pytest.raises(apk_target.TargetError) as error:
        apk_target.read_secrets(tmp_path, environ={})
    assert "BAGI_APK_KEYSTORE" in str(error.value) and "BAGI_APK_KEY_ALIAS" in str(error.value)
    assert SECRET not in str(error.value)
    write_env(tmp_path, ["BAGI_APK_KEYSTORE=none.jks", "BAGI_APK_KEY_ALIAS=a", f"BAGI_APK_STORE_PASSWORD={SECRET}"])
    with pytest.raises(apk_target.TargetError, match="does not exist"):
        apk_target.read_secrets(tmp_path, environ={})


def test_the_version_code_is_the_commit_count(repo: Path) -> None:
    assert apk_target.version_code(repo) == 3


def test_a_worktree_finds_the_env_of_the_main_checkout(repo: Path, tmp_path: Path) -> None:
    worktree = tmp_path / "build-worktree"
    git(repo, "worktree", "add", "-q", "--detach", str(worktree))
    assert apk_target.owner_checkout(worktree) == repo.resolve()


def test_the_venv_linked_into_a_worktree_leaves_its_tree_clean_for_the_gate(repo: Path, tmp_path: Path) -> None:
    (repo / ".venv" / "bin").mkdir(parents=True)
    worktree = tmp_path / "build-worktree"
    git(repo, "worktree", "add", "-q", "--detach", str(worktree))
    apk_target.alltests.link_venvs(apk_target.owner_checkout(worktree), worktree)
    assert (worktree / ".venv").resolve() == (repo / ".venv").resolve()
    seen = []
    gate = lambda root, ignored: (seen.append(apk_target.alltests_results.uncommitted(root, ignored)), Verdict(True, ""))[1]
    assert apk_target.check_publish(worktree, environ={}, gate=gate) == ""
    assert seen == [[]]


class Verdict:
    def __init__(self, green: bool, message: str, commit: str = ""):
        self.green, self.message, self.commit = green, message, commit


def test_publish_refuses_a_branch_under_review_before_the_gate(repo: Path) -> None:
    asked = []
    refused = apk_target.check_publish(repo, environ={"TODO_BUILD_BRANCH": "todo/x"}, gate=lambda *a, **k: asked.append(1))
    assert "todo/x" in refused and not asked


def test_publish_follows_the_alltests_gate(repo: Path) -> None:
    assert apk_target.check_publish(repo, environ={}, gate=lambda *a, **k: Verdict(False, "red")) == "red"
    assert apk_target.check_publish(repo, environ={}, gate=lambda *a, **k: Verdict(True, "green")) == ""


def test_publish_sends_the_apk_as_an_app_with_the_token(tmp_path: Path) -> None:
    apk = tmp_path / "Game.apk"
    apk.write_bytes(b"PK")
    sent = {}

    def upload(site, page, path, sha, token, kind, access):
        sent.update(site=site, page=page, path=path, token=token, kind=kind, access=access)
        return {"versionCode": 3}

    write_env(tmp_path, ["ENGINE_SITE_UPLOAD_TOKEN=tok"])
    assert apk_target.publish(apk, "site.test", "game-android", tmp_path, environ={}, upload=upload) == {"versionCode": 3}
    assert sent["kind"] is apk_target.site_upload.APP and sent["token"] == "tok" and sent["page"] == "game-android"
    assert sent["access"] == "approved"
    with pytest.raises(apk_target.TargetError, match="ENGINE_SITE_UPLOAD_TOKEN"):
        apk_target.publish(apk, "site.test", "game-android", tmp_path / "nowhere", environ={}, upload=upload)


class Gate:
    """A fake alltests gate whose result turns green once the fake test run has recorded one."""

    def __init__(self, commit: str, result: str | None):
        self.commit, self.result, self.runs = commit, result, []

    def check(self, root, ignored=()):
        return Verdict(self.result == "green", f"alltests is {self.result or 'missing'}", self.commit)

    def recorded(self, root, commit):
        return None if self.result is None else {"status": self.result}

    def tests(self, root, commit, area, outcome="green"):
        self.runs.append((commit, area))
        self.result = outcome
        return ""


def notices_text(folder: Path) -> str:
    """The notices file of an Android build: the bundler's text and the section `android_notices.append` makes on a fake NDK."""
    host = folder / "ndk" / "toolchains" / "llvm" / "prebuilt" / "host"
    (host / "sysroot").mkdir(parents=True)
    (host / "NOTICE").write_text("LLVM text\n", encoding="utf-8")
    (host / "sysroot" / "NOTICE").write_text("bionic text\n", encoding="utf-8")
    notices = folder / "THIRD_PARTY_NOTICES.txt"
    notices.write_text("engine text\n", encoding="utf-8")
    assert android_notices.append(notices, folder / "ndk", "Release") == []
    return notices.read_text(encoding="utf-8")


def write_apk(path: Path, notices: str | None) -> Path:
    path.parent.mkdir(exist_ok=True)
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr("classes.dex", "signed elsewhere")
        if notices is not None:
            archive.writestr(android_notices.APK_ENTRY, notices)
    return path


def ready_apk(tmp_path: Path, notices: str | None = None) -> Path:
    apk = write_apk(tmp_path / "outside" / "BagiDemo.apk", notices_text(tmp_path / "fake") if notices is None else notices)
    write_env(tmp_path, ["ENGINE_SITE_UPLOAD_TOKEN=tok"])
    return apk


def no_build(*args, **kwargs):
    raise AssertionError("the ready APK must not be built or signed again")


def publish_ready(repo: Path, tmp_path: Path, gate: Gate, environ: dict, monkeypatch, tests=None, notices: str | None = None) -> tuple[str, dict]:
    monkeypatch.setattr(apk_target, "run_cmake", no_build)
    monkeypatch.setattr(apk_target, "build_signed_apk", no_build)
    sent = {}

    def upload(site, page, path, sha, token, kind, access):
        sent.update(path=path, bytes=path.read_bytes(), sha=sha)
        return {"versionName": "3-abc"}

    line = apk_target.publish_file(repo, ready_apk(tmp_path, notices), "site.test", "demo-android", tmp_path, "engine", environ=environ,
                                   gate=gate.check, tests=tests or gate.tests, recorded=gate.recorded, upload=upload)
    return line, sent


def test_publish_file_uploads_the_same_bytes_without_a_build(repo: Path, tmp_path: Path, monkeypatch) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), "green")
    line, sent = publish_ready(repo, tmp_path, gate, {}, monkeypatch)
    assert line == "published: https://site.test/demo-android/ (3-abc)"
    assert zipfile.is_zipfile(sent["path"]) and sent["sha"] == apk_target.site_upload.file_sha256(sent["path"])
    assert gate.runs == []


def test_publish_file_refuses_an_apk_without_the_ndk_section_before_the_gate(repo: Path, tmp_path: Path, monkeypatch) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), None)
    with pytest.raises(apk_target.TargetError, match="has no section"):
        publish_ready(repo, tmp_path, gate, {}, monkeypatch, notices="engine text only\n")
    assert gate.runs == []


def test_check_notices_names_the_missing_title(tmp_path: Path) -> None:
    text = notices_text(tmp_path / "fake").replace(android_notices.TITLE_PREFIX + android_notices.BIONIC_TITLE, "Licence text: renamed")
    with pytest.raises(apk_target.TargetError, match=re.escape(android_notices.BIONIC_TITLE)):
        apk_target.check_notices(write_apk(tmp_path / "bad" / "Game.apk", text))
    apk_target.check_notices(write_apk(tmp_path / "good" / "Game.apk", notices_text(tmp_path / "fake2")))


def build_with_fake_tools(tmp_path: Path, monkeypatch, notices: str | None) -> Path:
    monkeypatch.setattr(apk_target.android_apk, "find_tools", lambda sdk: None)
    monkeypatch.setattr(apk_target.android_apk, "read_build", lambda path: type("Game", (), {"target": "BagiDemo", "editor": False})())
    monkeypatch.setattr(apk_target.android_apk, "build_apk", lambda game, options, tools, signing: write_apk(options.out, notices))
    secrets = apk_target.Secrets(tmp_path / "k.jks", "alias", "pw", "pw")
    return apk_target.build_signed_apk(tmp_path, "BagiDemo", secrets, package=None, label=None, orientation="all", code=1, name="1-abc", sdk=None)


def test_the_build_fails_for_an_apk_without_the_section_and_returns_the_path_with_it(tmp_path: Path, monkeypatch) -> None:
    out = tmp_path / "build" / apk_target.PRESET / "apk" / "BagiDemo.apk"
    out.parent.mkdir(parents=True)
    with pytest.raises(apk_target.TargetError, match="has no section"):
        build_with_fake_tools(tmp_path, monkeypatch, "engine text only\n")
    assert build_with_fake_tools(tmp_path, monkeypatch, notices_text(tmp_path / "fake")) == out


def built_by_main(repo: Path, tmp_path: Path, monkeypatch, *arguments: str) -> tuple[list, list, str]:
    """`main` up to the packer: the cmake steps, what the packer got and the path it was told to write."""
    steps = Steps(repo)
    packed = []
    monkeypatch.setattr(apk_target.shader_cook, "host_system", lambda: "Darwin")
    monkeypatch.setattr(apk_target, "run_cmake", functools.partial(apk_target.run_cmake, runner=steps))
    monkeypatch.setattr(apk_target, "owner_checkout", lambda root: tmp_path)
    monkeypatch.setattr(apk_target, "read_secrets", lambda env_dir: apk_target.Secrets(tmp_path / "k.jks", "alias", "pw", "pw"))
    monkeypatch.setattr(apk_target.android_apk, "find_tools", lambda sdk: None)
    editor = "--editor" in arguments
    descriptions = []

    def read_build(path):
        descriptions.append(path)
        return type("Game", (), {"target": "BagiDemo", "editor": editor})()

    def build_apk(app, options, tools, signing):
        packed.append(options)
        options.out.parent.mkdir(parents=True, exist_ok=True)
        write_apk(options.out, notices_text(tmp_path / "fake"))

    monkeypatch.setattr(apk_target.android_apk, "read_build", read_build)
    monkeypatch.setattr(apk_target.android_apk, "build_apk", build_apk)
    assert apk_target.main(["--target", "BagiDemo", "--root", str(repo), "--no-tests", *arguments]) == 0
    return steps.commands, packed, descriptions[0].relative_to(repo).as_posix()


@pytest.mark.parametrize("arguments, preset, file, package, label, orientation", [
    ([], "android-release", "BagiDemo.apk", "dev.bagi.demo", "BagiDemo", "landscape"),
    (["--editor"], "android-editor", "BagiDemoEditor.apk", "dev.bagi.demo.editor", "BagiDemo Editor", "all"),
])
def test_editor_picks_the_preset_the_path_and_the_names(repo: Path, tmp_path: Path, monkeypatch, arguments, preset, file, package,
                                                        label, orientation) -> None:
    commands, packed, description = built_by_main(repo, tmp_path, monkeypatch, *arguments)

    assert commands[-2][:3] == ["cmake", "--preset", preset]
    assert commands[-1] == ["cmake", "--build", "--preset", preset, "--target", "BagiDemo"]
    assert description == f"build/{preset}/android/BagiDemo.json"
    options = packed[0]
    assert options.out == repo / "build" / preset / "apk" / file
    assert (options.package, options.label, options.orientation) == (package, label, orientation)


def test_publish_file_refuses_a_branch_under_review(repo: Path, tmp_path: Path, monkeypatch) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), None)
    with pytest.raises(apk_target.TargetError, match="todo/x"):
        publish_ready(repo, tmp_path, gate, {"TODO_BUILD_BRANCH": "todo/x"}, monkeypatch)
    assert gate.runs == []


def test_publish_file_starts_the_missing_test_run_and_publishes_on_green(repo: Path, tmp_path: Path, monkeypatch) -> None:
    head = git(repo, "rev-parse", "HEAD")
    gate = Gate(head, None)
    line, _ = publish_ready(repo, tmp_path, gate, {"TODO_BUILD_SHA": head}, monkeypatch)
    assert gate.runs == [(head, "engine")] and line.startswith("published: ")


def test_publish_file_refuses_when_the_started_run_is_red(repo: Path, tmp_path: Path, monkeypatch) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), None)
    with pytest.raises(apk_target.TargetError, match="not published: alltests is red"):
        publish_ready(repo, tmp_path, gate, {}, monkeypatch, tests=lambda root, commit, area: gate.tests(root, commit, area, "red"))
    assert len(gate.runs) == 1


def test_publish_file_never_runs_an_old_red_result_again(repo: Path, tmp_path: Path, monkeypatch) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), "red")
    with pytest.raises(apk_target.TargetError, match="not published: alltests is red"):
        publish_ready(repo, tmp_path, gate, {}, monkeypatch)
    assert gate.runs == []


def test_publish_file_refuses_a_worktree_at_another_commit(repo: Path, tmp_path: Path, monkeypatch) -> None:
    gate = Gate(git(repo, "rev-parse", "HEAD"), "green")
    with pytest.raises(apk_target.TargetError, match="the build was made at"):
        publish_ready(repo, tmp_path, gate, {"TODO_BUILD_SHA": git(repo, "rev-parse", "HEAD~1")}, monkeypatch)


def test_the_started_test_run_is_the_engines_alltests_on_that_commit(repo: Path) -> None:
    seen = []
    runner = lambda command, **kwargs: (seen.append(command), subprocess.CompletedProcess(command, 3))[1]
    assert apk_target.start_alltests(repo, "abc123", "mahjong", runner) == ""
    script = seen[0].index(str(apk_target.ALLTESTS_SCRIPT))
    assert seen[0][script + 1:] == ["--repo", str(repo.resolve()), "--commit", "abc123", "--area", "mahjong", "--wait"]
    failed = lambda command, **kwargs: subprocess.CompletedProcess(command, 1)
    assert "recorded nothing" in apk_target.start_alltests(repo, "abc123", "engine", failed)


@pytest.mark.parametrize("system, start", [("Darwin", ["/usr/sbin/taskpolicy", "-a", sys.executable]),
                                           ("Linux", [sys.executable]), ("Windows", [sys.executable])])
def test_on_macos_the_gate_starts_the_run_out_of_the_background_band(repo: Path, monkeypatch, system: str, start: list) -> None:
    monkeypatch.setattr(publish_gate.platform, "system", lambda: system)
    command = publish_gate.alltests_command(repo, "abc123", "engine")
    assert command[:command.index(str(publish_gate.ALLTESTS_SCRIPT))] == start


def test_publish_file_takes_the_apk_from_the_environment(tmp_path: Path, monkeypatch, capsys) -> None:
    seen = {}
    monkeypatch.setattr(apk_target, "owner_checkout", lambda root: tmp_path)
    monkeypatch.setattr(apk_target, "publish_file",
                        lambda root, apk, site, page, env_dir, area, preset: seen.update(apk=apk, page=page) or "published: x")
    monkeypatch.setenv("TODO_PUBLISH_FILE", str(tmp_path / "ready.apk"))
    assert apk_target.main(["--target", "BagiDemo", "--publish", "demo-android", "--publish-file", "--root", str(tmp_path)]) == 0
    assert seen == {"apk": (tmp_path / "ready.apk").resolve(), "page": "demo-android"}
    assert capsys.readouterr().out.splitlines()[-1] == "published: x"
    with pytest.raises(SystemExit):
        apk_target.main(["--target", "BagiDemo", "--publish-file"])


class Spawned:
    def __init__(self):
        self.calls = []
        self.pid = 4242

    def __call__(self, command, **kwargs):
        self.calls.append((command, kwargs))
        return self


@pytest.fixture
def alltests_home(tmp_path, monkeypatch) -> Path:
    home = tmp_path / "alltests-home"
    monkeypatch.setenv(apk_target.alltests_results.HOME_VARIABLE, str(home))
    return home


def test_a_build_starts_the_full_test_run_in_the_background_and_does_not_wait(repo: Path, tmp_path: Path, alltests_home) -> None:
    worktree = tmp_path / "build-worktree"
    git(repo, "worktree", "add", "-q", "--detach", str(worktree))
    spawn = Spawned()
    line = apk_target.start_background_tests(worktree, "engine", environ={}, recorded=lambda root, commit: None,
                                             running=lambda work: None, spawn=spawn)
    command, options = spawn.calls[0]
    head = git(repo, "rev-parse", "HEAD")
    assert command[-7:] == ["--repo", str(repo.resolve()), "--commit", head, "--area", "engine", "--wait"]
    assert options.items() >= bagi_process.detached_options().items()
    assert options["stdin"] is subprocess.DEVNULL and options["cwd"] == str(repo.resolve())
    assert "in the background (pid 4242" in line and (alltests_home / "game" / apk_target.BACKGROUND_LOG).is_file()


def test_a_build_with_a_result_or_a_run_going_starts_no_run(repo: Path, alltests_home) -> None:
    spawn = Spawned()
    head = git(repo, "rev-parse", "HEAD")
    line = apk_target.start_background_tests(repo, "engine", environ={}, recorded=lambda root, commit: {"status": "green", "tests": 7},
                                             running=lambda work: None, spawn=spawn)
    assert "has a result already" in line and spawn.calls == []
    line = apk_target.start_background_tests(repo, "engine", environ={}, recorded=lambda root, commit: None,
                                             running=lambda work: head, spawn=spawn)
    assert "is going already" in line and spawn.calls == []


def test_a_build_of_a_branch_under_review_starts_no_run(repo: Path, alltests_home) -> None:
    spawn = Spawned()
    line = apk_target.start_background_tests(repo, "engine", environ={"TODO_BUILD_BRANCH": "todo/x"}, recorded=lambda root, commit: None,
                                             running=lambda work: None, spawn=spawn)
    assert "todo/x" in line and spawn.calls == []


def test_publish_waits_for_the_run_the_build_started_and_starts_no_second(repo: Path, tmp_path: Path, monkeypatch) -> None:
    """The run Publish starts carries --wait: alltests.py then waits for the build's run and takes its result (tools/alltests tests)."""
    head = git(repo, "rev-parse", "HEAD")
    gate = Gate(head, None)
    commands = []

    def runner(command, **kwargs):
        commands.append(command)
        gate.result = "green"
        return subprocess.CompletedProcess(command, 0)

    line, _ = publish_ready(repo, tmp_path, gate, {}, monkeypatch,
                            tests=lambda root, commit, area: apk_target.start_alltests(root, commit, area, runner))
    assert len(commands) == 1 and commands[0][-1] == "--wait" and line.startswith("published: ")


@pytest.fixture
def darwin(monkeypatch) -> None:
    monkeypatch.setattr(publish_gate.platform, "system", lambda: "Darwin")


def presets(*names: str, include: tuple = (), hidden: bool = False) -> str:
    return json.dumps({"version": 6, "include": list(include), "testPresets": [{"name": name, "hidden": hidden} for name in names]})


@pytest.mark.parametrize("files, declared", [
    ({"CMakePresets.json": presets("macos-debug-all", "macos-debug-apk")}, "apk"),
    # A game: its own file includes the engine's, and an included path is relative to the file that names it
    ({"CMakePresets.json": presets(include=("engine/CMakePresets.json",)),
      "engine/CMakePresets.json": presets(include=("tests/Presets.json",)),
      "engine/tests/Presets.json": presets("macos-debug-apk")}, "apk"),
    ({"CMakePresets.json": presets(include=("other.json",)), "other.json": presets(include=("CMakePresets.json",))}, ""),
    ({"CMakePresets.json": presets("macos-debug-apk", hidden=True)}, ""),
    ({"CMakePresets.json": presets("test-apk", "windows-msvc-debug-apk", "macos-debug-apks")}, ""),
    ({"CMakeUserPresets.json": presets("macos-debug-apk")}, ""),
    ({"CMakePresets.json": presets(include=("gone.json",))}, ""),
    ({"CMakePresets.json": "{broken"}, ""),
])
def test_a_suite_is_declared_by_a_visible_test_preset_of_this_os(tmp_path: Path, darwin, files: dict, declared: str) -> None:
    for name, text in files.items():
        (tmp_path / name).parent.mkdir(parents=True, exist_ok=True)
        (tmp_path / name).write_text(text, encoding="utf-8")
    assert apk_target.declared_suite(tmp_path, "apk") == declared


def declare_apk_suite(repo: Path) -> str:
    """Commits a preset file that declares the suite; the new HEAD."""
    (repo / "CMakePresets.json").write_text(presets("macos-debug-apk"), encoding="utf-8")
    git(repo, "add", "CMakePresets.json")
    git(repo, "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", "presets")
    return git(repo, "rev-parse", "HEAD")


def write_results(repo: Path, commit: str, full: str = "", suite: str = "") -> None:
    results = apk_target.alltests_results
    data = results.empty_results("game")
    if full:
        data["results"][commit] = {"status": full, "presets": ["macos-debug-all", "macos-profile-all"], "tests": 90, "failed": ["Full.Case"]}
    if suite:
        results.ledger(data, "apk")["results"][commit] = {"status": suite, "suite": "apk", "tests": 19, "failed": ["Apk.Case"]}
    results.save(results.default_results_file(repo), data)


def publish_over_results(repo: Path, tmp_path: Path, runner) -> str:
    """--publish-file with the real gate over the results file; only the test run's process and the upload are fakes."""
    return apk_target.publish_file(repo, ready_apk(tmp_path), "site.test", "demo-android", tmp_path, "engine", environ={},
                                   tests=functools.partial(apk_target.start_alltests, runner=runner),
                                   upload=lambda *args, **kwargs: {"versionName": "4-abc"})


def no_run(*args, **kwargs):
    raise AssertionError("no test run is expected")


def test_publish_file_takes_a_green_suite_beside_a_red_full_run(repo: Path, tmp_path: Path, darwin, alltests_home) -> None:
    head = declare_apk_suite(repo)
    write_results(repo, head, full="red", suite="green")
    assert publish_over_results(repo, tmp_path, no_run).startswith("published: ")


def test_publish_file_refuses_a_red_suite_without_a_run(repo: Path, tmp_path: Path, darwin, alltests_home) -> None:
    write_results(repo, declare_apk_suite(repo), suite="red")
    with pytest.raises(apk_target.TargetError, match="not published: alltests of the apk suite is red .*Apk.Case"):
        publish_over_results(repo, tmp_path, no_run)


@pytest.mark.parametrize("declared, options", [(True, ["--suite", "apk", "--wait"]), (False, ["--wait"])])
def test_publish_file_runs_the_declared_suite_of_a_commit_without_a_result(repo: Path, tmp_path: Path, darwin, alltests_home,
                                                                           declared: bool, options: list) -> None:
    head = declare_apk_suite(repo) if declared else git(repo, "rev-parse", "HEAD")
    # A red full run answers for no suite; without a suite it is the answer, so that repository starts from nothing
    if declared:
        write_results(repo, head, full="red")
    commands = []

    def runner(command, **kwargs):
        commands.append(command)
        write_results(repo, head, full="" if declared else "green", suite="green" if declared else "")
        return subprocess.CompletedProcess(command, 0)

    assert publish_over_results(repo, tmp_path, runner).startswith("published: ")
    assert len(commands) == 1 and commands[0][commands[0].index("--area") + 2:] == options


def test_a_repository_without_the_suite_keeps_the_full_run_gate(repo: Path, tmp_path: Path, darwin, alltests_home) -> None:
    write_results(repo, git(repo, "rev-parse", "HEAD"), full="red", suite="green")
    with pytest.raises(apk_target.TargetError, match="not published: alltests is red"):
        publish_over_results(repo, tmp_path, no_run)


@pytest.mark.parametrize("suite, said", [("green", "BAGI_APK_KEYSTORE"), ("", "--suite apk")])
def test_a_publishing_build_is_gated_by_the_declared_suite_before_it_builds(repo: Path, tmp_path: Path, darwin, alltests_home,
                                                                            monkeypatch, capsys, suite: str, said: str) -> None:
    for name in (apk_target.KEYSTORE, apk_target.KEY_ALIAS, apk_target.STORE_PASSWORD, "TODO_BUILD_BRANCH"):
        monkeypatch.delenv(name, raising=False)
    write_results(repo, declare_apk_suite(repo), full="red", suite=suite)
    argv = ["--target", "BagiDemo", "--publish", "demo-android", "--root", str(repo), "--env-dir", str(tmp_path)]
    assert apk_target.main(argv) == apk_target.android_apk.EXIT_FAIL
    # Past the gate the command stops at the key it has none of
    assert said in capsys.readouterr().err


@pytest.mark.parametrize("declared, suite", [(True, "apk"), (False, "")])
def test_a_build_starts_the_run_that_gates_its_apk(repo: Path, tmp_path: Path, darwin, monkeypatch, declared: bool, suite: str) -> None:
    if declared:
        declare_apk_suite(repo)
    started = []
    monkeypatch.setattr(apk_target, "read_secrets", lambda env_dir: None)
    monkeypatch.setattr(apk_target, "run_cmake", lambda root, target, shader_dir=None, preset="": None)
    monkeypatch.setattr(apk_target, "build_signed_apk", lambda *args, **kwargs: tmp_path / "BagiDemo.apk")
    monkeypatch.setattr(apk_target, "start_background_tests", lambda root, area, suite: started.append(suite) or "alltests: x")
    assert apk_target.main(["--target", "BagiDemo", "--root", str(repo)]) == 0
    assert started == [suite]
    assert apk_target.main(["--target", "BagiDemo", "--root", str(repo), "--no-tests"]) == 0
    assert started == [suite]


def test_the_background_run_of_a_suite_has_its_command_and_its_log(repo: Path, alltests_home) -> None:
    write_results(repo, git(repo, "rev-parse", "HEAD"), full="red")
    spawn = Spawned()
    line = apk_target.start_background_tests(repo, "engine", environ={}, spawn=spawn, suite="apk")
    assert spawn.calls[0][0][-5:] == ["--area", "engine", "--suite", "apk", "--wait"]
    assert "started the apk suite of" in line and "background-apk.log" in line
    assert (alltests_home / "game" / "background-apk.log").is_file() and not (alltests_home / "game" / apk_target.BACKGROUND_LOG).exists()


@pytest.mark.parametrize("live, wanted, going", [("", "apk", True), ("apk", "apk", True), ("apk", "", False)])
def test_a_live_run_stops_a_background_run_only_when_it_answers_for_it(repo: Path, alltests_home, live: str, wanted: str,
                                                                       going: bool) -> None:
    spawn = Spawned()
    lock = alltests_home / "game" / apk_target.alltests.LOCK_FILE
    lock.parent.mkdir(parents=True)
    lock.write_text(f"{os.getppid()}\n{git(repo, 'rev-parse', 'HEAD')}\n{live}\n", encoding="utf-8")
    line = apk_target.start_background_tests(repo, "engine", environ={}, spawn=spawn, suite=wanted)
    assert ("is going already" in line) == going and len(spawn.calls) == (0 if going else 1)


class Steps:
    """A subprocess.run that records its commands and makes the cook's folder when the cook target runs."""

    def __init__(self, root: Path, fail: str = "") -> None:
        self.root = root
        self.fail = fail
        self.commands: list[list[str]] = []

    def __call__(self, command, cwd, check):
        self.commands.append(command)
        assert cwd == self.root
        if command[-1].endswith("Cook") and not self.fail:
            (self.root / "build" / command[3] / "cooked" / "BagiDemo" / "layer0" / "config" / "shaders").mkdir(parents=True)
        return subprocess.CompletedProcess(command, 1 if self.fail and command[-1] == self.fail else 0)


def test_the_build_cooks_the_shaders_first_and_configures_with_their_folder(repo: Path, monkeypatch) -> None:
    monkeypatch.setattr(apk_target.shader_cook, "host_system", lambda: "Darwin")
    steps = Steps(repo)

    apk_target.run_cmake(repo, "BagiDemo", runner=steps)

    cooked = repo / "build" / "macos-release" / "cooked" / "BagiDemo"
    assert steps.commands == [["cmake", "--preset", "macos-release"],
                              ["cmake", "--build", "--preset", "macos-release", "--target", "BagiDemoCook"],
                              ["cmake", "--preset", "android-release", f"-DENGINE_ANDROID_SHADER_DIR={cooked}"],
                              ["cmake", "--build", "--preset", "android-release", "--target", "BagiDemo"]]


def test_a_cook_that_fails_stops_the_build_before_the_android_configure(repo: Path, monkeypatch) -> None:
    monkeypatch.setattr(apk_target.shader_cook, "host_system", lambda: "Darwin")
    steps = Steps(repo, fail="BagiDemoCook")

    with pytest.raises(apk_target.TargetError, match="BagiDemoCook"):
        apk_target.run_cmake(repo, "BagiDemo", runner=steps)

    assert all("android-release" not in command for command in steps.commands)


def test_a_given_cook_is_used_and_nothing_is_cooked(repo: Path, tmp_path: Path) -> None:
    cooked = tmp_path / "cook"
    (cooked / "layer0" / "config" / "shaders").mkdir(parents=True)
    steps = Steps(repo)

    apk_target.run_cmake(repo, "BagiDemo", cooked, runner=steps)

    assert steps.commands[0] == ["cmake", "--preset", "android-release", f"-DENGINE_ANDROID_SHADER_DIR={cooked}"]
    assert len(steps.commands) == 2


def test_a_folder_that_is_no_cook_is_refused_before_any_step(repo: Path, tmp_path: Path) -> None:
    steps = Steps(repo)

    with pytest.raises(apk_target.TargetError, match="not a cook of BagiDemo"):
        apk_target.run_cmake(repo, "BagiDemo", tmp_path, runner=steps)

    assert steps.commands == []


def test_a_machine_without_a_desktop_preset_is_told_to_pass_the_folder(repo: Path, monkeypatch) -> None:
    monkeypatch.setattr(apk_target.shader_cook, "host_system", lambda: "Linux")

    with pytest.raises(apk_target.TargetError, match="--shader-dir"):
        apk_target.run_cmake(repo, "BagiDemo", runner=Steps(repo))
