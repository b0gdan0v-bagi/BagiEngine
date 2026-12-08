"""pc_sync.py over real repositories: a bare origin of the engine and of a game, the engine's checkout and the game's beside it
(the game carries the engine as the submodule `engine`). No network, no dependence on the user's git configuration."""

import json
import subprocess
import sys
from pathlib import Path

import pytest

SYNC_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SYNC_DIR))

import pc_sync  # noqa: E402

PC = "tester/box"
GAME = "BagiEngine-Game"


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


def commit(repo: Path, name: str) -> str:
    (repo / f"{name}.txt").write_text(name, encoding="utf-8")
    git(repo, "add", f"{name}.txt")
    git(repo, "commit", "-q", "-m", name)
    return git(repo, "rev-parse", "HEAD")


class Rig:
    """`remotes/engine.git` and `remotes/game.git` (bare); `ws/BagiEngine` and `ws/BagiEngine-Game` the checkouts under test,
    on main, the game taking part in the engine's config."""

    def __init__(self, tmp_path: Path):
        self.tmp = tmp_path
        remotes, seeds = tmp_path / "remotes", tmp_path / "seeds"
        self.ws = tmp_path / "ws"
        for folder in (remotes, seeds, self.ws):
            folder.mkdir()
        self.engine_origin, self.game_origin = remotes / "engine.git", remotes / "game.git"
        for bare in (self.engine_origin, self.game_origin):
            subprocess.run(["git", "init", "-q", "--bare", "-b", "main", str(bare)], check=True)
        self.engine_seed = self.seed(seeds / "engine", self.engine_origin)
        commit(self.engine_seed, "engine-base")
        git(self.engine_seed, "push", "-q", "origin", "main")
        self.game_seed = self.seed(seeds / "game", self.game_origin)
        git(self.game_seed, "submodule", "add", "-q", str(self.engine_origin), "engine")
        commit(self.game_seed, "game-base")
        git(self.game_seed, "push", "-q", "origin", "main")
        self.engine = self.ws / "BagiEngine"
        self.game = self.ws / GAME
        git(self.ws, "clone", "-q", str(self.engine_origin), str(self.engine))
        git(self.ws, "clone", "-q", "--recurse-submodules", str(self.game_origin), str(self.game))
        git(self.engine, "config", "--local", "--add", pc_sync.CONFIG_GAME, GAME)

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
        """The repository's row and the engine/ rows of the games, by name."""
        code, report = self.run(capsys, *args, repo=repo)
        rows = {row["repo"]: row for row in report.get("rows", [])}
        rows |= {kit["game"]: kit for kit in report.get("kits", [])}
        return code, rows

    def adopt(self, capsys) -> None:
        for repo in (self.engine, self.game):
            code, rows = self.rows(capsys, "adopt", repo=repo)
            assert code == 0, rows


@pytest.fixture
def rig(tmp_path) -> Rig:
    return Rig(tmp_path)


def test_adopt_from_the_engine_makes_its_branch_only(rig, capsys):
    code, rows = rig.rows(capsys, "adopt")
    assert code == 0 and rows["engine"]["state"] == "made" and GAME not in rows
    assert git(rig.engine, "symbolic-ref", "--short", "HEAD") == PC
    assert git(rig.game, "symbolic-ref", "--short", "HEAD") == "main"
    code, rows = rig.rows(capsys, "adopt")
    assert code == 0 and rows["engine"]["state"] == "already"


def test_adopt_from_a_game_puts_it_and_its_engine_on_the_pc_branch(rig, capsys):
    pointer = git(rig.game, "rev-parse", "HEAD:engine")
    code, rows = rig.rows(capsys, "adopt", repo=rig.game)
    assert code == 0 and rows[GAME]["state"] == "made" and rows[GAME]["kit"]["state"] == "made"
    for repo in (rig.game, rig.game / "engine"):
        assert git(repo, "symbolic-ref", "--short", "HEAD") == PC
    assert git(rig.game / "engine", "rev-parse", "HEAD") == pointer  # no pointer moves
    _, rows = rig.rows(capsys, "adopt", repo=rig.game)
    assert rows[GAME]["state"] == "already" and rows[GAME]["kit"]["state"] == "already"


def test_adopt_takes_a_pc_branch_that_exists_when_one_side_holds_the_other(rig, capsys):
    git(rig.engine, "branch", PC)  # cut by hand before the helper existed
    commit(rig.engine, "on-main")  # main ahead of it: fast-forward
    git(rig.game, "switch", "-q", "-c", PC)
    commit(rig.game, "on-pc")  # the PC branch ahead of main: switched to
    git(rig.game, "switch", "-q", "main")
    assert rig.rows(capsys, "adopt")[1]["engine"]["state"] == "fast-forward"
    assert rig.rows(capsys, "adopt", repo=rig.game)[1][GAME]["state"] == "switched"
    assert git(rig.engine, "rev-parse", PC) == git(rig.engine, "rev-parse", "main")


def test_adopt_refuses_a_diverged_pc_branch_another_branch_and_changes(rig, capsys):
    git(rig.engine, "switch", "-q", "-c", PC)
    commit(rig.engine, "pc-side")
    git(rig.engine, "switch", "-q", "main")
    commit(rig.engine, "main-side")
    code, rows = rig.rows(capsys, "adopt")
    assert code == 2 and "diverged" in rows["engine"]["problem"]
    git(rig.game, "switch", "-q", "-c", "feature/x")
    code, rows = rig.rows(capsys, "adopt", repo=rig.game)
    assert code == 2 and "switch to main" in rows[GAME]["problem"]
    git(rig.game, "switch", "-q", "main")
    (rig.game / "loose.txt").write_text("x", encoding="utf-8")
    _, rows = rig.rows(capsys, "adopt", repo=rig.game)
    assert "uncommitted" in rows[GAME]["problem"]


def test_engine_status_reads_the_games_engine_and_a_moved_pointer_is_not_a_change(rig, capsys):
    rig.adopt(capsys)
    commit(rig.game / "engine", "engine-work")  # the game's engine/ moved: work for collect
    code, rows = rig.rows(capsys, "status")
    assert code == 0, rows
    assert rows[GAME]["pointer_moved"] and not rows[GAME]["in_kit"] and not rows[GAME]["in_main"]
    assert rows["engine"]["to_take"] == 0 and rows["engine"]["changelog_driver"] is False
    code, rows = rig.rows(capsys, "status", repo=rig.game)
    assert code == 2 and not rows[GAME]["dirty"] and rows[GAME]["kit"]["pointer_moved"]
    assert "commit the pointer" in rows[GAME]["problem"]
    git(rig.engine, "switch", "-q", "main")
    code, rows = rig.rows(capsys, "status")
    assert code == 2 and "not on tester/box" in rows["engine"]["problem"]


def test_games_beside_the_engine_are_undecided_until_the_config_names_them(rig, capsys):
    other = rig.ws / "BagiEngine-Other"
    git(rig.ws, "clone", "-q", str(rig.game_origin), str(other))
    (rig.ws / "notes").mkdir()
    _, report = rig.run(capsys, "status")
    assert report["undecided"] == ["BagiEngine-Other"]
    git(rig.engine, "config", "--local", "--add", pc_sync.CONFIG_EXCLUDE, "BagiEngine-Other")
    _, report = rig.run(capsys, "status")
    assert report["undecided"] == [] and report["excluded"] == ["BagiEngine-Other"]
    assert [row["repo"] for row in report["rows"]] == ["engine"] and [kit["game"] for kit in report["kits"]] == [GAME]


def test_collect_fast_forwards_the_engine_or_leaves_a_ref_for_the_merge(rig, capsys):
    rig.adopt(capsys)
    work = commit(rig.game / "engine", "from-the-game")
    code, rows = rig.rows(capsys, "collect")
    assert code == 0 and rows[GAME]["state"] == "fast-forward"
    assert git(rig.engine, "rev-parse", "HEAD") == work
    _, rows = rig.rows(capsys, "collect")
    assert rows[GAME]["state"] == "has it"
    commit(rig.engine, "engine-side")
    commit(rig.game / "engine", "game-side")
    _, rows = rig.rows(capsys, "collect")
    assert rows[GAME]["state"] == "diverged" and rows[GAME]["titles"] == ["game-side"]
    assert git(rig.engine, "rev-parse", f"refs/sync/{GAME}") == git(rig.game / "engine", "rev-parse", "HEAD")


def test_the_engine_moves_no_game(rig, capsys):
    rig.adopt(capsys)
    pointer = git(rig.game / "engine", "rev-parse", "HEAD")
    commit(rig.engine, "engine-work")
    for command in ("status", "collect", "advance"):
        rig.rows(capsys, command)
    assert git(rig.game / "engine", "rev-parse", "HEAD") == pointer
    assert rig.run(capsys, "take")[0] == 1 and rig.run(capsys, "follow")[0] == 1


def push_engine_main(rig, capsys) -> str:
    """The owner's push of the engine's main, then the game's fetch: what makes an engine commit fit for a game's main."""
    git(rig.engine, "push", "-q", "origin", "main")
    rig.rows(capsys, "fetch", repo=rig.game)
    return git(rig.engine, "rev-parse", "main")


def test_take_fast_forwards_the_games_engine_to_the_engines_origin_main(rig, capsys):
    rig.adopt(capsys)
    commit(rig.engine, "not-pushed")
    rig.rows(capsys, "advance")  # on the engine's local main only: not taken
    rig.rows(capsys, "fetch", repo=rig.game)
    code, rows = rig.rows(capsys, "take", repo=rig.game)
    assert code == 0 and rows[GAME]["moved"] is False
    head = push_engine_main(rig, capsys)
    _, rows = rig.rows(capsys, "status", repo=rig.game)
    assert rows[GAME]["kit"]["behind_origin"] == 1
    code, rows = rig.rows(capsys, "take", repo=rig.game)
    assert code == 0 and rows[GAME]["moved"] and rows[GAME]["kit"]["pointer_moved"]
    assert git(rig.game / "engine", "rev-parse", "HEAD") == head
    assert git(rig.game / "engine", "symbolic-ref", "--short", "HEAD") == PC
    code, rows = rig.rows(capsys, "advance", repo=rig.game)
    assert code == 2 and "commit the pointer" in rows[GAME]["problem"]
    git(rig.game, "commit", "-q", "-am", "Update engine")
    code, rows = rig.rows(capsys, "advance", repo=rig.game)
    assert code == 0 and rows[GAME]["moved"]


def test_take_refuses_an_engine_with_work_the_engines_origin_lacks(rig, capsys):
    rig.adopt(capsys)
    commit(rig.game / "engine", "not-collected")
    git(rig.game, "commit", "-q", "-am", "pointer to local engine work")
    rig.rows(capsys, "fetch", repo=rig.game)
    code, rows = rig.rows(capsys, "take", repo=rig.game)
    assert code == 2 and "the engine's /sync" in rows[GAME]["problem"]
    rig.rows(capsys, "collect")
    rig.rows(capsys, "advance")
    push_engine_main(rig, capsys)
    code, rows = rig.rows(capsys, "take", repo=rig.game)
    assert code == 0 and rows[GAME]["moved"] is False and rows[GAME]["kit"]["on_origin"]


def test_a_games_main_takes_only_a_pointer_on_the_engines_origin(rig, capsys):
    rig.adopt(capsys)
    commit(rig.game / "engine", "local-engine-work")
    git(rig.game, "commit", "-q", "-am", "pointer to local engine work")
    rig.rows(capsys, "fetch", repo=rig.game)
    code, rows = rig.rows(capsys, "advance", repo=rig.game)
    assert code == 2 and "push the engine's main" in rows[GAME]["problem"] and rows[GAME]["pointer_on_origin"] is False
    rig.rows(capsys, "collect")
    rig.rows(capsys, "advance")
    push_engine_main(rig, capsys)
    code, rows = rig.rows(capsys, "advance", repo=rig.game)
    assert code == 0 and rows[GAME]["moved"]


def test_a_game_needs_no_engine_checkout_beside_it(rig, capsys):
    rig.adopt(capsys)
    commit(rig.engine, "engine-work")
    rig.rows(capsys, "advance")
    head = push_engine_main(rig, capsys)
    elsewhere = rig.tmp / "elsewhere"
    elsewhere.mkdir()
    rig.engine.rename(elsewhere / "BagiEngine")
    code, rows = rig.rows(capsys, "take", repo=rig.game)
    assert code == 0 and git(rig.game / "engine", "rev-parse", "HEAD") == head


def other_pc_moves_the_games_pointer(rig) -> str:
    """Another PC takes a newer engine into the game and pushes both mains."""
    git(rig.game_seed, "pull", "-q", "origin", "main")
    other = rig.tmp / "other-engine"
    git(rig.tmp, "clone", "-q", str(rig.engine_origin), str(other))
    newer = commit(other, "other-pc-engine")
    git(other, "push", "-q", "origin", "main")
    git(rig.game_seed / "engine", "fetch", "-q", "origin")
    git(rig.game_seed / "engine", "checkout", "-q", newer)
    git(rig.game_seed, "commit", "-q", "-am", "pointer of the other PC")
    git(rig.game_seed, "push", "-q", "origin", "main")
    return newer


def test_follow_puts_the_engine_on_the_pointer_a_merge_of_origin_brought(rig, capsys):
    rig.adopt(capsys)
    newer = other_pc_moves_the_games_pointer(rig)
    code, rows = rig.rows(capsys, "fetch", repo=rig.game)
    assert code == 0 and rows[GAME]["to_take"] == 1
    git(rig.game, "merge", "-q", "--no-edit", "origin/main")
    code, rows = rig.rows(capsys, "status", repo=rig.game)
    assert code == 2 and rows[GAME]["kit"]["pointer_moved"]
    code, rows = rig.rows(capsys, "follow", repo=rig.game)
    assert code == 0 and rows[GAME]["moved"] and git(rig.game / "engine", "rev-parse", "HEAD") == newer
    code, rows = rig.rows(capsys, "advance", repo=rig.game)
    assert code == 0 and rows[GAME]["moved"]


def conflict_on_the_pointer(game: Path, base: str, ours: str, theirs: str) -> None:
    """An index whose only conflict is the gitlink `engine`, as a merge leaves it."""
    git(game, "update-index", "--force-remove", "engine")
    entries = "".join(f"160000 {sha} {stage}\tengine\n" for stage, sha in ((1, base), (2, ours), (3, theirs)))
    subprocess.run(["git", "-C", str(game), "update-index", "--index-info"], input=entries, text=True, check=True)


def test_follow_takes_the_newer_side_of_a_pointer_conflict_and_refuses_two_apart(rig, capsys):
    rig.adopt(capsys)
    base = git(rig.game, "rev-parse", "HEAD:engine")
    newer = other_pc_moves_the_games_pointer(rig)
    rig.rows(capsys, "fetch", repo=rig.game)
    conflict_on_the_pointer(rig.game, base, base, newer)
    code, rows = rig.rows(capsys, "follow", repo=rig.game)
    assert code == 0 and rows[GAME]["conflict"] and git(rig.game / "engine", "rev-parse", "HEAD") == newer
    assert git(rig.game, "ls-files", "-u", "--", "engine") == "" and git(rig.game, "rev-parse", ":engine") == newer
    git(rig.game, "reset", "-q", "--hard")
    git(rig.game / "engine", "reset", "-q", "--hard", base)
    apart = commit(rig.game / "engine", "this-pc-engine")
    conflict_on_the_pointer(rig.game, base, apart, newer)
    code, rows = rig.rows(capsys, "follow", repo=rig.game)
    assert code == 2 and "apart" in rows[GAME]["problem"]


def test_collect_needs_the_engine_on_its_pc_branch_and_clean(rig, capsys):
    rig.adopt(capsys)
    (rig.engine / "loose.txt").write_text("x", encoding="utf-8")
    assert rig.run(capsys, "collect")[0] == 1
    assert rig.run(capsys, "collect", repo=rig.game)[0] == 1


def test_advance_moves_main_only_by_a_fast_forward_over_origins_main(rig, capsys):
    rig.adopt(capsys)
    head = commit(rig.engine, "pc-work")
    code, rows = rig.rows(capsys, "advance")
    assert code == 0 and rows["engine"]["moved"] and git(rig.engine, "rev-parse", "main") == head
    git(rig.engine_seed, "pull", "-q", "origin", "main")
    commit(rig.engine_seed, "other-pc")
    git(rig.engine_seed, "push", "-q", "origin", "main")
    code, rows = rig.rows(capsys, "fetch")
    assert code == 0 and rows["engine"]["to_take"] == 1
    code, rows = rig.rows(capsys, "advance")
    assert code == 2 and "lacks origin/main" in rows["engine"]["problem"]


def test_advance_refuses_a_main_with_commits_the_pc_branch_lacks(rig, capsys):
    rig.adopt(capsys)
    git(rig.game, "branch", "-f", "main", git(rig.game, "commit-tree", "-p", "main", "-m", "stray", "main^{tree}"))
    code, rows = rig.rows(capsys, "advance", repo=rig.game)
    assert code == 2 and "merge main into" in rows[GAME]["problem"]


def test_pushes_names_main_and_the_pc_branch_ahead_of_origin(rig, capsys):
    rig.adopt(capsys)
    commit(rig.engine, "pc-work")
    capsys.readouterr()
    assert pc_sync.main(["pushes", "--repo", str(rig.engine)]) == 0
    assert capsys.readouterr().out.splitlines() == [f"git -C {rig.engine} push origin {PC}"]
    rig.rows(capsys, "advance")
    assert pc_sync.main(["pushes", "--repo", str(rig.engine)]) == 0
    assert capsys.readouterr().out.splitlines() == [f"git -C {rig.engine} push origin main", f"git -C {rig.engine} push origin {PC}"]
    assert pc_sync.main(["pushes", "--repo", str(rig.game)]) == 0
    assert capsys.readouterr().out.splitlines() == [f"git -C {rig.game} push origin {PC}"]


def test_a_worker_folder_and_a_submodule_are_refused(rig, capsys):
    worker = rig.tmp / "worker"
    git(rig.engine, "worktree", "add", "-q", "--detach", str(worker))
    assert rig.run(capsys, "status", repo=worker)[0] == 1
    assert rig.run(capsys, "status", repo=rig.game / "engine")[0] == 1


def test_the_pc_name_follows_the_loops_rule(rig, monkeypatch, capsys):
    monkeypatch.delenv("BAGI_USER")
    monkeypatch.delenv("BAGI_PC")
    assert rig.run(capsys, "status")[0] == 1  # no name at all
    (rig.engine / ".env").write_text("BAGI_USER=tester\nBAGI_PC=box\n", encoding="utf-8")
    assert pc_sync.pc_branch(rig.engine) == PC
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


def test_a_detached_engine_is_refused_by_collect_and_take_and_adopted_where_it_stands(rig, capsys):
    git(rig.engine, "switch", "-q", "-c", PC)
    git(rig.game, "switch", "-q", "-c", PC)
    sub = rig.game / "engine"
    head = git(sub, "rev-parse", "HEAD")
    git(sub, "switch", "-q", "--detach", "HEAD")
    code, rows = rig.rows(capsys, "collect")
    assert code == 2 and "detached" in rows[GAME]["problem"]
    for command in ("take", "follow"):
        code, rows = rig.rows(capsys, command, repo=rig.game)
        assert code == 2 and "detached" in rows[GAME]["problem"]
    _, rows = rig.rows(capsys, "adopt", repo=rig.game)
    assert rows[GAME]["kit"]["state"] == "made"
    assert git(sub, "symbolic-ref", "--short", "HEAD") == PC and git(sub, "rev-parse", "HEAD") == head


def test_a_game_whose_engine_is_not_checked_out_is_refused(rig, capsys):
    bare = rig.ws / "BagiEngine-Bare"
    git(rig.ws, "clone", "-q", str(rig.game_origin), str(bare))  # no --recurse-submodules
    git(rig.engine, "config", "--local", "--add", pc_sync.CONFIG_GAME, bare.name)
    rig.adopt(capsys)
    code, rows = rig.rows(capsys, "collect")
    assert code == 2 and "not checked out" in rows[bare.name]["problem"] and rows[GAME]["state"] == "has it"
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


def test_fetch_without_a_remote_is_a_refusal(rig, capsys):
    rig.adopt(capsys)
    git(rig.game, "remote", "remove", "origin")
    code, rows = rig.rows(capsys, "fetch", repo=rig.game)
    assert code == 2 and rows[GAME]["problem"] == "no remote origin"
    code, rows = rig.rows(capsys, "fetch")
    assert code == 0 and rows["engine"]["fetched"]


def test_changes_leave_out_the_engine_pointer_and_nothing_else(rig):
    commit(rig.game / "engine", "moved")
    (rig.game / "loose.txt").write_text("x", encoding="utf-8")
    assert [line[3:] for line in pc_sync.changes(rig.game)] == ["loose.txt"]
    assert [line[3:] for line in pc_sync.changes(rig.engine)] == []
