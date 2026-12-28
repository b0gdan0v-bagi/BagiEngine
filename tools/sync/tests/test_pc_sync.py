"""pc_sync.py over real repositories: a bare origin of the engine and of an app, the engine's checkout and the app's beside it
(the app carries the engine as the submodule `engine`, its engine/ on the app branch `tile/<user>/<pc>`). No network, no
dependence on the user's git configuration."""

import json
import subprocess
import sys
from pathlib import Path

import pytest

SYNC_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SYNC_DIR))

import pc_sync  # noqa: E402

PC = "tester/box"
APP = "BagiEngine-App"
AREA = "tile"
KIT_BRANCH = f"{AREA}/{PC}"
AREAS = f"| Area | `<area>` | `<R>` | `<base>` |\n|---|---|---|---|\n| game | `{AREA}` | `.` | `main` |\n| engine | `engine` | `engine` | x |\n"


@pytest.fixture(autouse=True)
def isolated_git(monkeypatch, tmp_path):
    config = tmp_path / "global.gitconfig"
    config.write_text("[protocol \"file\"]\n\tallow = always\n", encoding="utf-8")  # local submodule clones
    monkeypatch.setenv("GIT_CONFIG_GLOBAL", str(config))
    monkeypatch.setenv("GIT_CONFIG_SYSTEM", str(tmp_path / "none.gitconfig"))
    monkeypatch.setenv("BAGI_USER", "tester")
    monkeypatch.setenv("BAGI_PC", "box")
    for who in ("AUTHOR", "COMMITTER"):
        monkeypatch.setenv(f"GIT_{who}_NAME", "Tester")
        monkeypatch.setenv(f"GIT_{who}_EMAIL", "tester@example.com")


def git(repo: Path, *args: str) -> str:
    result = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True, encoding="utf-8", check=True)
    return result.stdout.strip()


def commit(repo: Path, name: str, text: str | None = None) -> str:
    path = repo / (name if "/" in name or "." in name else f"{name}.txt")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text if text is not None else name, encoding="utf-8")
    git(repo, "add", str(path.relative_to(repo)))
    git(repo, "commit", "-q", "-m", name)
    return git(repo, "rev-parse", "HEAD")


def header(major: int, minor: int, patch: int, note: str = "") -> str:
    return (f"#pragma once\n// {note}\n#define BE_ENGINE_VERSION_MAJOR {major}\n#define BE_ENGINE_VERSION_MINOR {minor}\n"
            f"#define BE_ENGINE_VERSION_PATCH {patch}\n")


def bump(repo: Path, minor: int, note: str = "", major: int = 0) -> str:
    """A commit that sets the engine's version header to <major>.<minor>.0."""
    path = repo / pc_sync.VERSION_HEADER
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(header(major, minor, 0, note), encoding="utf-8")
    git(repo, "add", pc_sync.VERSION_HEADER)
    git(repo, "commit", "-q", "-m", f"version {major}.{minor}.0 {note}".strip())
    return git(repo, "rev-parse", "HEAD")


class Rig:
    """`remotes/engine.git` and `remotes/app.git` (bare); `ws/BagiEngine` and `ws/BagiEngine-App` the checkouts under test,
    on main."""

    def __init__(self, tmp_path: Path):
        self.tmp = tmp_path
        remotes, seeds = tmp_path / "remotes", tmp_path / "seeds"
        self.ws = tmp_path / "ws"
        for folder in (remotes, seeds, self.ws):
            folder.mkdir()
        self.engine_origin, self.app_origin = remotes / "engine.git", remotes / "app.git"
        for bare in (self.engine_origin, self.app_origin):
            subprocess.run(["git", "init", "-q", "--bare", "-b", "main", str(bare)], check=True)
        self.engine_seed = self.seed(seeds / "engine", self.engine_origin)
        commit(self.engine_seed, "engine-base")
        git(self.engine_seed, "push", "-q", "origin", "main")
        self.app_seed = self.seed(seeds / "app", self.app_origin)
        git(self.app_seed, "submodule", "add", "-q", str(self.engine_origin), "engine")
        commit(self.app_seed, pc_sync.AREA_FILE, AREAS)
        git(self.app_seed, "push", "-q", "origin", "main")
        self.engine = self.ws / "BagiEngine"
        self.app = self.ws / APP
        git(self.ws, "clone", "-q", str(self.engine_origin), str(self.engine))
        git(self.ws, "clone", "-q", "--recurse-submodules", str(self.app_origin), str(self.app))

    @staticmethod
    def seed(path: Path, origin: Path) -> Path:
        subprocess.run(["git", "init", "-q", "-b", "main", str(path)], check=True)
        git(path, "remote", "add", "origin", str(origin))
        return path

    def run(self, capsys, *args: str, repo: Path | None = None) -> tuple[int, dict]:
        capsys.readouterr()
        code = pc_sync.main([args[0], "--repo", str(repo or self.engine), "--json", *args[1:]])
        out = capsys.readouterr().out
        return code, (json.loads(out) if out.strip() else {})

    def rows(self, capsys, *args: str, repo: Path | None = None) -> tuple[int, dict]:
        """The repository's row by name."""
        code, report = self.run(capsys, *args, repo=repo)
        return code, {row["repo"]: row for row in report.get("rows", [])}

    def adopt(self, capsys) -> None:
        for repo in (self.engine, self.app):
            code, rows = self.rows(capsys, "adopt", repo=repo)
            assert code == 0, rows

    def pushes(self, capsys, repo: Path) -> list[str]:
        capsys.readouterr()
        assert pc_sync.main(["pushes", "--repo", str(repo)]) == 0
        return [line for line in capsys.readouterr().out.splitlines() if line]


@pytest.fixture
def rig(tmp_path) -> Rig:
    return Rig(tmp_path)


# --- adopt -----------------------------------------------------------------------------------------------------------------------


def test_adopt_from_the_engine_makes_its_branch_only(rig, capsys):
    code, rows = rig.rows(capsys, "adopt")
    assert code == 0 and rows["engine"]["state"] == "made" and APP not in rows
    assert git(rig.engine, "symbolic-ref", "--short", "HEAD") == PC
    assert git(rig.app, "symbolic-ref", "--short", "HEAD") == "main"
    code, rows = rig.rows(capsys, "adopt")
    assert code == 0 and rows["engine"]["state"] == "already"


def test_adopt_from_a_app_puts_its_engine_on_the_app_branch(rig, capsys):
    pointer = git(rig.app, "rev-parse", "HEAD:engine")
    code, rows = rig.rows(capsys, "adopt", repo=rig.app)
    assert code == 0 and rows[APP]["state"] == "made" and rows[APP]["kit"]["state"] == "made"
    assert git(rig.app, "symbolic-ref", "--short", "HEAD") == PC
    assert git(rig.app / "engine", "symbolic-ref", "--short", "HEAD") == KIT_BRANCH
    assert git(rig.app / "engine", "rev-parse", "HEAD") == pointer  # no pointer moves
    _, rows = rig.rows(capsys, "adopt", repo=rig.app)
    assert rows[APP]["state"] == "already" and rows[APP]["kit"]["state"] == "already"


def test_adopt_moves_an_engine_on_the_old_pc_branch_and_drops_the_push_guard(rig, capsys):
    sub = rig.app / "engine"
    git(rig.app, "switch", "-q", "-c", PC)
    git(sub, "switch", "-q", "-c", PC)
    head = commit(sub, "engine-work-of-the-old-model")
    git(rig.app, "commit", "-q", "-am", "pointer")
    git(sub, "config", "remote.origin.pushurl", "no-push: push the engine from its own checkout")
    code, rows = rig.rows(capsys, "status", repo=rig.app)
    assert code == 2 and "run adopt" in rows[APP]["problem"]
    code, rows = rig.rows(capsys, "adopt", repo=rig.app)
    assert code == 0 and rows[APP]["kit"]["state"] == "made" and rows[APP]["kit"]["push_guard"] == "removed"
    assert git(sub, "symbolic-ref", "--short", "HEAD") == KIT_BRANCH and git(sub, "rev-parse", "HEAD") == head
    assert subprocess.run(["git", "-C", str(sub), "config", "remote.origin.pushurl"], capture_output=True).returncode == 1
    assert rig.rows(capsys, "status", repo=rig.app)[0] == 0


def test_adopt_takes_a_pc_branch_that_exists_when_one_side_holds_the_other(rig, capsys):
    git(rig.engine, "branch", PC)  # cut by hand before the helper existed
    commit(rig.engine, "on-main")  # main ahead of it: fast-forward
    git(rig.app, "switch", "-q", "-c", PC)
    commit(rig.app, "on-pc")  # the PC branch ahead of main: switched to
    git(rig.app, "switch", "-q", "main")
    assert rig.rows(capsys, "adopt")[1]["engine"]["state"] == "fast-forward"
    assert rig.rows(capsys, "adopt", repo=rig.app)[1][APP]["state"] == "switched"
    assert git(rig.engine, "rev-parse", PC) == git(rig.engine, "rev-parse", "main")


def test_adopt_refuses_a_diverged_pc_branch_another_branch_and_changes(rig, capsys):
    git(rig.engine, "switch", "-q", "-c", PC)
    commit(rig.engine, "pc-side")
    git(rig.engine, "switch", "-q", "main")
    commit(rig.engine, "main-side")
    code, rows = rig.rows(capsys, "adopt")
    assert code == 2 and "diverged" in rows["engine"]["problem"]
    git(rig.app, "switch", "-q", "-c", "feature/x")
    code, rows = rig.rows(capsys, "adopt", repo=rig.app)
    assert code == 2 and "switch to main" in rows[APP]["problem"]
    git(rig.app, "switch", "-q", "main")
    (rig.app / "loose.txt").write_text("x", encoding="utf-8")
    _, rows = rig.rows(capsys, "adopt", repo=rig.app)
    assert "uncommitted" in rows[APP]["problem"]


def test_a_app_without_its_area_row_is_an_error(rig, capsys):
    (rig.app / pc_sync.AREA_FILE).write_text("# no areas\n", encoding="utf-8")
    assert rig.run(capsys, "status", repo=rig.app)[0] == 1


# --- the engine ------------------------------------------------------------------------------------------------------------------


def push_app_branch(rig, branch: str, *files: str) -> str:
    """Another PC's app branch of the engine on origin, changing the files."""
    other = rig.tmp / f"clone-{branch.replace('/', '-')}"
    git(rig.tmp, "clone", "-q", str(rig.engine_origin), str(other))
    git(other, "switch", "-q", "-c", branch)
    for name in files:
        commit(other, name, f"{branch} {name}")
    git(other, "push", "-q", "origin", branch)
    return git(other, "rev-parse", "HEAD")


def test_engine_status_lists_the_app_branches_and_the_files_two_of_them_change(rig, capsys):
    rig.adopt(capsys)
    push_app_branch(rig, "tile/tester/box", "src/a.cpp", "src/shared.h")
    push_app_branch(rig, "cards/tester/win", "src/b.cpp", "src/shared.h")
    push_app_branch(rig, "todo/tester/box", "src/c.cpp")  # three parts, but no app branch
    push_app_branch(rig, "tester/win", "src/shared.h")  # another PC's branch
    code, rows = rig.rows(capsys, "fetch")
    assert code == 0, rows
    branches = {row["branch"]: row for row in rows["engine"]["app_branches"]}
    assert sorted(branches) == ["cards/tester/win", "tile/tester/box"]
    assert branches["tile/tester/box"]["ahead"] == 2 and branches["tile/tester/box"]["files"] == ["src/a.cpp", "src/shared.h"]
    assert rows["engine"]["overlaps"] == {"src/shared.h": ["cards/tester/win", "tile/tester/box"]}


def test_engine_status_shows_a_apps_moved_pointer_as_no_change_but_a_refusal(rig, capsys):
    rig.adopt(capsys)
    commit(rig.app / "engine", "engine-work")
    code, rows = rig.rows(capsys, "status", repo=rig.app)
    assert code == 2 and not rows[APP]["dirty"] and rows[APP]["kit"]["pointer_moved"]
    assert "commit the pointer" in rows[APP]["problem"]
    assert rig.rows(capsys, "status")[0] == 0
    git(rig.engine, "switch", "-q", "main")
    code, rows = rig.rows(capsys, "status")
    assert code == 2 and "not on tester/box" in rows["engine"]["problem"]


def test_the_engine_moves_no_app(rig, capsys):
    rig.adopt(capsys)
    pointer = git(rig.app / "engine", "rev-parse", "HEAD")
    commit(rig.engine, "engine-work")
    for command in ("status", "fetch", "advance"):
        rig.rows(capsys, command)
    assert git(rig.app / "engine", "rev-parse", "HEAD") == pointer
    assert rig.run(capsys, "take")[0] == 1 and rig.run(capsys, "follow")[0] == 1


def test_advance_moves_main_only_by_a_fast_forward_over_origins_main(rig, capsys):
    rig.adopt(capsys)
    head = commit(rig.engine, "pc-work")
    code, rows = rig.rows(capsys, "advance")
    assert code == 0 and rows["engine"]["moved"] and git(rig.engine, "rev-parse", "main") == head
    assert rows["engine"]["tag"] == "" and not rows["engine"]["tag_made"]  # no version header: no tag
    git(rig.engine_seed, "pull", "-q", "origin", "main")
    commit(rig.engine_seed, "other-pc")
    git(rig.engine_seed, "push", "-q", "origin", "main")
    code, rows = rig.rows(capsys, "fetch")
    assert code == 0 and rows["engine"]["to_take"] == 1
    code, rows = rig.rows(capsys, "advance")
    assert code == 2 and "lacks origin/main" in rows["engine"]["problem"]


def test_advance_refuses_a_main_with_commits_the_pc_branch_lacks(rig, capsys):
    rig.adopt(capsys)
    git(rig.app, "branch", "-f", "main", git(rig.app, "commit-tree", "-p", "main", "-m", "stray", "main^{tree}"))
    code, rows = rig.rows(capsys, "advance", repo=rig.app)
    assert code == 2 and "merge main into" in rows[APP]["problem"]


def test_advance_tags_mains_version_on_the_tip_of_main(rig, capsys):
    rig.adopt(capsys)
    bump(rig.engine, 2)
    tip = commit(rig.engine, "after-the-bump")
    code, rows = rig.rows(capsys, "advance")
    assert code == 0 and rows["engine"]["tag"] == "v0.2.0" and rows["engine"]["tag_made"]
    assert git(rig.engine, "rev-parse", "v0.2.0^{commit}") == tip == git(rig.engine, "rev-parse", "main")
    assert git(rig.engine, "cat-file", "-t", "v0.2.0") == "tag"  # annotated
    commit(rig.engine, "no-version-change")
    code, rows = rig.rows(capsys, "advance")
    assert code == 0 and rows["engine"]["moved"] and not rows["engine"]["tag_made"] and pc_sync.tags(rig.engine) == ["v0.2.0"]
    bump(rig.engine, 10)
    rig.rows(capsys, "advance")
    assert pc_sync.tags(rig.engine) == ["v0.10.0", "v0.2.0"]  # by number, not by text
    released = bump(rig.engine, 0, major=1)
    rig.rows(capsys, "advance")
    assert pc_sync.tags(rig.engine) == ["v1.0.0", "v0.10.0", "v0.2.0"]
    assert git(rig.engine, "rev-parse", "v1.0.0^{commit}") == released


def test_a_new_tag_holds_a_branch_merged_after_the_bump(rig, capsys):
    rig.adopt(capsys)
    git(rig.engine, "switch", "-q", "-c", "app-work")
    work = commit(rig.engine, "app-work")
    git(rig.engine, "switch", "-q", PC)
    bump(rig.engine, 2)
    git(rig.engine, "merge", "-q", "--no-ff", "-m", "Merge the app branch", "app-work")
    code, _ = rig.rows(capsys, "advance")
    assert code == 0 and pc_sync.is_ancestor(rig.engine, work, "v0.2.0")


def test_advance_does_not_make_a_tag_origin_has(rig, capsys):
    rig.adopt(capsys)
    bump(rig.engine_seed, 2)
    git(rig.engine_seed, "push", "-q", "origin", "main")
    rig.rows(capsys, "fetch")
    git(rig.engine_seed, "tag", "-a", "v0.2.0", "-m", "v0.2.0")
    git(rig.engine_seed, "push", "-q", "origin", "v0.2.0")  # after its commit was fetched: the next fetch still brings it
    rig.rows(capsys, "fetch")
    git(rig.engine, "merge", "-q", "origin/main")
    commit(rig.engine, "pc-work")
    code, rows = rig.rows(capsys, "advance")
    assert code == 0 and rows["engine"]["moved"] and rows["engine"]["tag"] == "v0.2.0" and not rows["engine"]["tag_made"]
    assert git(rig.engine, "rev-parse", "v0.2.0") == git(rig.engine_seed, "rev-parse", "v0.2.0")


def test_a_version_of_origins_main_without_a_tag_is_tagged_there(rig, capsys):
    rig.adopt(capsys)
    bump(rig.engine_seed, 2)
    released = commit(rig.engine_seed, "released-by-another-pc")
    git(rig.engine_seed, "push", "-q", "origin", "main")
    rig.rows(capsys, "fetch")
    git(rig.engine, "merge", "-q", "origin/main")
    commit(rig.engine, "pc-work")
    code, rows = rig.rows(capsys, "advance")
    assert code == 0 and rows["engine"]["tag_made"] and git(rig.engine, "rev-parse", "v0.2.0^{commit}") == released


def test_pushes_names_main_its_tags_and_the_pc_branch_ahead_of_origin(rig, capsys):
    rig.adopt(capsys)
    commit(rig.engine, "pc-work")
    assert rig.pushes(capsys, rig.engine) == [f"git -C {rig.engine} push origin {PC}"]
    bump(rig.engine, 3)
    rig.rows(capsys, "advance")
    assert rig.pushes(capsys, rig.engine) == [f"git -C {rig.engine} push origin main", f"git -C {rig.engine} push origin v0.3.0",
                                              f"git -C {rig.engine} push origin {PC}"]
    git(rig.engine, "push", "-q", "origin", "main", "v0.3.0", PC)
    rig.rows(capsys, "fetch")
    assert rig.pushes(capsys, rig.engine) == []


# --- an app ----------------------------------------------------------------------------------------------------------------------


def push_kit_branch(rig, capsys) -> None:
    """The owner's push of the app's engine/ branch, then the app's fetch: what makes its engine commit fit for main."""
    git(rig.app / "engine", "push", "-q", "origin", KIT_BRANCH)
    rig.rows(capsys, "fetch", repo=rig.app)


def test_pushes_of_a_app_name_its_engine_branch_first(rig, capsys):
    rig.adopt(capsys)
    commit(rig.app / "engine", "engine-work")
    git(rig.app, "commit", "-q", "-am", "pointer")
    assert rig.pushes(capsys, rig.app) == [f"git -C {rig.app / 'engine'} push origin {KIT_BRANCH}",
                                            f"git -C {rig.app} push origin {PC}"]


def push_plan(rig, capsys, *repos: Path) -> dict:
    capsys.readouterr()
    args = ["pushes", "--json"]
    for repo in repos:
        args += ["--repo", str(repo)]
    assert pc_sync.main(args) == 0
    return json.loads(capsys.readouterr().out)


def states(plan: dict) -> list[tuple[str, str, str, int | None]]:
    return [(entry["repo"], entry["ref"], entry["state"], entry["ahead"]) for entry in plan["refs"]]


def test_pushes_json_lists_every_ref_of_the_checkouts_given_with_its_state(rig, capsys):
    rig.adopt(capsys)
    commit(rig.app / "engine", "engine-work")
    git(rig.app, "commit", "-q", "-am", "pointer")
    commit(rig.engine, "pc-work")
    git(rig.engine, "push", "-q", "origin", PC)
    commit(rig.engine, "more-pc-work")
    rig.rows(capsys, "fetch")
    plan = push_plan(rig, capsys, rig.engine, rig.app)
    assert plan["pc"] == PC
    assert states(plan) == [("engine", "main", "ok", 0), ("engine", PC, "ahead", 1),
                            (f"{APP}/engine", KIT_BRANCH, "new", None), (APP, "main", "ok", 0), (APP, PC, "new", None)]
    assert [entry["command"] for entry in plan["refs"] if entry["state"] in pc_sync.PUSHABLE] == \
        rig.pushes(capsys, rig.engine) + rig.pushes(capsys, rig.app)
    assert plan["refs"][2]["dir"] == str(rig.app / "engine")


def test_pushes_json_names_a_diverged_or_behind_branch_and_never_its_push(rig, capsys):
    rig.adopt(capsys)
    git(rig.engine, "push", "-q", "origin", PC)
    other = rig.tmp / "other"
    git(rig.tmp, "clone", "-q", "-b", PC, str(rig.engine_origin), str(other))
    commit(other, "from-another-clone")
    git(other, "push", "-q", "origin", PC)
    rig.rows(capsys, "fetch")
    assert states(push_plan(rig, capsys, rig.engine))[-1] == ("engine", PC, "behind", 0)
    commit(rig.engine, "local-work")
    entry = push_plan(rig, capsys, rig.engine)["refs"][-1]
    assert (entry["state"], entry["ahead"], entry["behind"]) == ("diverged", 1, 1) and "/sync" in entry["reason"]
    assert rig.pushes(capsys, rig.engine) == []


def test_pushes_json_lists_a_tag_origin_lacks_and_skips_a_folder_that_is_no_checkout(rig, capsys):
    rig.adopt(capsys)
    bump(rig.engine, 3)
    rig.rows(capsys, "advance")
    stray = rig.tmp / "playrix"
    stray.mkdir()
    plan = push_plan(rig, capsys, stray, rig.engine)
    assert plan["refs"][0]["state"] == "skip" and plan["refs"][0]["command"] == ""
    assert [(entry["ref"], entry["kind"], entry["state"]) for entry in plan["refs"][1:]] == \
        [("main", "branch", "ahead"), ("v0.3.0", "tag", "new"), (PC, "branch", "new")]


def test_only_pushes_takes_several_repositories(rig, capsys):
    rig.adopt(capsys)
    assert pc_sync.main(["status", "--repo", str(rig.engine), "--repo", str(rig.app)]) == 1


def test_a_apps_main_takes_only_a_pointer_on_a_branch_of_the_engines_origin(rig, capsys):
    rig.adopt(capsys)
    commit(rig.app / "engine", "local-engine-work")
    git(rig.app, "commit", "-q", "-am", "pointer to local engine work")
    rig.rows(capsys, "fetch", repo=rig.app)
    code, rows = rig.rows(capsys, "advance", repo=rig.app)
    assert code == 2 and KIT_BRANCH in rows[APP]["problem"] and rows[APP]["pointer_on_origin"] is False
    assert rows[APP]["kit"]["unpushed"] is None
    push_kit_branch(rig, capsys)
    code, rows = rig.rows(capsys, "advance", repo=rig.app)
    assert code == 0 and rows[APP]["moved"] and rows[APP]["kit"]["unpushed"] == 0


def other_pc_moves_the_apps_pointer(rig, base: str | None = None) -> str:
    """Another PC does engine work for the app on its own app branch and pushes it and the app's main."""
    git(rig.app_seed, "pull", "-q", "origin", "main")
    other = rig.tmp / "other-engine"
    git(rig.tmp, "clone", "-q", str(rig.engine_origin), str(other))
    git(other, "switch", "-q", "-c", f"{AREA}/tester/other", *([base] if base else []))
    newer = commit(other, "other-pc-engine")
    git(other, "push", "-q", "origin", f"{AREA}/tester/other")
    git(rig.app_seed / "engine", "fetch", "-q", "origin")
    git(rig.app_seed / "engine", "checkout", "-q", newer)
    git(rig.app_seed, "commit", "-q", "-am", "pointer of the other PC")
    git(rig.app_seed, "push", "-q", "origin", "main")
    return newer


def test_follow_puts_the_engine_on_the_pointer_a_merge_of_origin_brought(rig, capsys):
    rig.adopt(capsys)
    newer = other_pc_moves_the_apps_pointer(rig)
    code, rows = rig.rows(capsys, "fetch", repo=rig.app)
    assert code == 0 and rows[APP]["to_take"] == 1
    git(rig.app, "merge", "-q", "--no-edit", "origin/main")
    code, rows = rig.rows(capsys, "status", repo=rig.app)
    assert code == 2 and rows[APP]["kit"]["pointer_moved"]
    code, rows = rig.rows(capsys, "follow", repo=rig.app)
    assert code == 0 and rows[APP]["moved"] and git(rig.app / "engine", "rev-parse", "HEAD") == newer
    assert git(rig.app / "engine", "symbolic-ref", "--short", "HEAD") == KIT_BRANCH  # the app branch, fast-forwarded
    code, rows = rig.rows(capsys, "advance", repo=rig.app)
    assert code == 0 and rows[APP]["moved"]  # the commit is on the other PC's app branch of origin


def conflict_on_the_pointer(app: Path, base: str, ours: str, theirs: str) -> None:
    """An index whose only conflict is the gitlink `engine`, as a merge leaves it."""
    git(app, "update-index", "--force-remove", "engine")
    entries = "".join(f"160000 {sha} {stage}\tengine\n" for stage, sha in ((1, base), (2, ours), (3, theirs)))
    subprocess.run(["git", "-C", str(app), "update-index", "--index-info"], input=entries, text=True, check=True)


def test_follow_takes_the_newer_side_of_a_pointer_conflict_and_refuses_two_apart(rig, capsys):
    rig.adopt(capsys)
    base = git(rig.app, "rev-parse", "HEAD:engine")
    newer = other_pc_moves_the_apps_pointer(rig)
    rig.rows(capsys, "fetch", repo=rig.app)
    conflict_on_the_pointer(rig.app, base, base, newer)
    code, rows = rig.rows(capsys, "follow", repo=rig.app)
    assert code == 0 and rows[APP]["conflict"] and git(rig.app / "engine", "rev-parse", "HEAD") == newer
    assert git(rig.app, "ls-files", "-u", "--", "engine") == "" and git(rig.app, "rev-parse", ":engine") == newer
    git(rig.app, "reset", "-q", "--hard")
    git(rig.app / "engine", "reset", "-q", "--hard", base)
    apart = commit(rig.app / "engine", "this-pc-engine")
    conflict_on_the_pointer(rig.app, base, apart, newer)
    code, rows = rig.rows(capsys, "follow", repo=rig.app)
    assert code == 2 and "apart" in rows[APP]["problem"] and "merge the engine branches" in rows[APP]["problem"]


# --- /sync engine ----------------------------------------------------------------------------------------------------------------


def release(rig, capsys, minor: int) -> str:
    """The engine's release: a version on its main, tagged by advance, pushed; the app's fetch sees the tag."""
    bump(rig.engine, minor)
    rig.rows(capsys, "advance")
    git(rig.engine, "push", "-q", "origin", "main", f"v0.{minor}.0")
    rig.rows(capsys, "fetch", repo=rig.app)
    return git(rig.engine, "rev-parse", "main")


def test_take_fast_forwards_the_app_branch_to_the_newest_tag(rig, capsys):
    rig.adopt(capsys)
    rig.rows(capsys, "fetch", repo=rig.app)
    code, rows = rig.rows(capsys, "take", repo=rig.app)
    assert code == 2 and "no version tag" in rows[APP]["problem"]
    release(rig, capsys, 2)
    head = release(rig, capsys, 3)
    _, rows = rig.rows(capsys, "status", repo=rig.app)
    assert rows[APP]["kit"]["tag"] == "v0.3.0" and rows[APP]["kit"]["behind_tag"] == 2 and not rows[APP]["kit"]["has_tag"]
    code, rows = rig.rows(capsys, "take", repo=rig.app)
    assert code == 0 and rows[APP]["state"] == "fast-forward" and rows[APP]["version"] == "0.3.0"
    assert git(rig.app / "engine", "rev-parse", "HEAD") == head
    assert git(rig.app / "engine", "symbolic-ref", "--short", "HEAD") == KIT_BRANCH
    code, rows = rig.rows(capsys, "advance", repo=rig.app)
    assert code == 2 and "commit the pointer" in rows[APP]["problem"]
    git(rig.app, "commit", "-q", "-am", "Update engine: 0.3.0")
    code, rows = rig.rows(capsys, "advance", repo=rig.app)
    assert code == 0 and rows[APP]["moved"]  # the tag's commit is on the engine's origin/main
    code, rows = rig.rows(capsys, "take", "--tag", "v0.2.0", repo=rig.app)
    assert code == 0 and rows[APP]["state"] == "has it" and not rows[APP]["moved"]


def test_take_leaves_a_app_branch_with_work_of_its_own_to_the_merge(rig, capsys):
    rig.adopt(capsys)
    commit(rig.app / "engine", "app-engine-work")
    git(rig.app, "commit", "-q", "-am", "pointer")
    head = git(rig.app / "engine", "rev-parse", "HEAD")
    release(rig, capsys, 4)
    code, rows = rig.rows(capsys, "take", repo=rig.app)
    assert code == 0 and rows[APP]["state"] == "merge" and rows[APP]["titles"] == ["app-engine-work"]
    assert git(rig.app / "engine", "rev-parse", "HEAD") == head
    assert rig.run(capsys, "take", "--tag", "0.4.0", repo=rig.app)[0] == 1


# --- refusals --------------------------------------------------------------------------------------------------------------------


def test_a_worker_folder_and_a_submodule_are_refused(rig, capsys):
    worker = rig.tmp / "worker"
    git(rig.engine, "worktree", "add", "-q", "--detach", str(worker))
    assert rig.run(capsys, "status", repo=worker)[0] == 1
    assert rig.run(capsys, "status", repo=rig.app / "engine")[0] == 1


def test_the_pc_name_follows_the_loops_rule(rig, monkeypatch, capsys):
    monkeypatch.delenv("BAGI_USER")
    monkeypatch.delenv("BAGI_PC")
    assert rig.run(capsys, "status")[0] == 1  # no name at all
    (rig.engine / ".env").write_text('BAGI_USER="tester"\nBAGI_PC=box # the Mac\n', encoding="utf-8")
    assert pc_sync.pc_branch(rig.engine) == PC
    (rig.engine / ".env").write_text('BAGI_USER=tester\nBAGI_PC="box\n', encoding="utf-8")
    with pytest.raises(pc_sync.SyncError, match="malformed"):
        pc_sync.pc_branch(rig.engine)
    (rig.engine / ".env").write_text("BAGI_USER=tester\nBAGI_PC=box\n", encoding="utf-8")
    git(rig.engine, "config", "--global", "bagi.pc", "other")
    with pytest.raises(pc_sync.SyncError, match="correct one of the two"):
        pc_sync.pc_branch(rig.engine)
    monkeypatch.setenv("BAGI_PC", "box")  # the environment comes first
    assert pc_sync.pc_branch(rig.engine) == PC
    monkeypatch.setenv("BAGI_PC", "Box")
    with pytest.raises(pc_sync.SyncError, match="lower-case"):
        pc_sync.pc_branch(rig.engine)
    monkeypatch.delenv("BAGI_PC")
    (rig.engine / ".env").write_text("BAGI_USER=tester\n", encoding="utf-8")
    git(rig.engine, "config", "--global", "--unset", "bagi.pc")
    with pytest.raises(pc_sync.SyncError, match="or neither"):
        pc_sync.pc_branch(rig.engine)


def test_a_detached_engine_is_refused_by_take_and_follow_and_adopted_where_it_stands(rig, capsys):
    git(rig.app, "switch", "-q", "-c", PC)
    sub = rig.app / "engine"
    head = git(sub, "rev-parse", "HEAD")
    git(sub, "switch", "-q", "--detach", "HEAD")
    for command in ("take", "follow"):
        code, rows = rig.rows(capsys, command, repo=rig.app)
        assert code == 2 and "detached" in rows[APP]["problem"]
    _, rows = rig.rows(capsys, "adopt", repo=rig.app)
    assert rows[APP]["kit"]["state"] == "made"
    assert git(sub, "symbolic-ref", "--short", "HEAD") == KIT_BRANCH and git(sub, "rev-parse", "HEAD") == head


def test_a_app_whose_engine_is_not_checked_out_is_refused(rig, capsys):
    bare = rig.ws / "BagiEngine-Bare"
    git(rig.ws, "clone", "-q", str(rig.app_origin), str(bare))  # no --recurse-submodules
    code, rows = rig.rows(capsys, "adopt", repo=bare)
    assert code == 2 and "not checked out" in rows[bare.name]["problem"]


def test_a_pc_branch_another_clone_pushed_is_refused(rig, capsys):
    git(rig.engine_seed, "pull", "-q", "origin", "main")
    git(rig.engine_seed, "switch", "-q", "-c", PC)
    commit(rig.engine_seed, "from-another-clone")
    git(rig.engine_seed, "push", "-q", "origin", PC)
    rig.rows(capsys, "fetch")
    code, rows = rig.rows(capsys, "adopt")
    assert code == 2 and "on the remote already" in rows["engine"]["problem"]
    git(rig.engine, "switch", "-q", "-c", PC, "main")
    code, rows = rig.rows(capsys, "status")
    assert code == 2 and "another clone pushed it" in rows["engine"]["problem"]


def test_a_app_branch_another_clone_pushed_is_refused(rig, capsys):
    rig.adopt(capsys)
    push_app_branch(rig, KIT_BRANCH, "src/from-another-clone.cpp")
    code, rows = rig.rows(capsys, "fetch", repo=rig.app)
    assert code == 2 and "another clone pushed it" in rows[APP]["kit"]["problem"]


def test_fetch_without_a_remote_is_a_refusal(rig, capsys):
    rig.adopt(capsys)
    git(rig.app, "remote", "remove", "origin")
    code, rows = rig.rows(capsys, "fetch", repo=rig.app)
    assert code == 2 and rows[APP]["problem"] == "no remote origin"
    code, rows = rig.rows(capsys, "fetch")
    assert code == 0 and rows["engine"]["fetched"]


def test_changes_leave_out_the_engine_pointer_and_nothing_else(rig):
    commit(rig.app / "engine", "moved")
    (rig.app / "loose.txt").write_text("x", encoding="utf-8")
    assert [line[3:] for line in pc_sync.changes(rig.app)] == ["loose.txt"]
    assert [line[3:] for line in pc_sync.changes(rig.engine)] == []
