"""`--backup` and `--content-version`, what the engine passes when it migrates a project on open (BECore/FileSystem/ProjectMigration.h)."""

import pytest
from conftest import ENGINE_ROOT

import migrate

STEP = """
from migrate import step

@step(from_version=1, name="nothing")
def run(doc, ctx):
    pass
"""

SCENE = "<SceneManager/>\n"
MANIFEST = '<project name="Game" startScene="Main"/>\n'
MIGRATED_SCENE = '<SceneManager contentVersion="2"/>\n'


@pytest.fixture(name="project")
def project_folder(tmp_path):
    root = tmp_path / "game"
    (root / "config").mkdir(parents=True)
    (root / "config" / "SceneConfig.xml").write_text(SCENE)
    (root / "project.xml").write_text(MANIFEST)
    return root


@pytest.fixture(name="run")
def run_migrate(tmp_path, capsys):
    steps = tmp_path / "steps"
    steps.mkdir()
    (steps / "s0001_nothing.py").write_text(STEP)

    def run(root, *args):
        code = migrate.main([str(root), *args], engine_steps=steps)
        captured = capsys.readouterr()
        return code, captured.out, captured.err

    return run


def files_below(folder):
    return {path.relative_to(folder).as_posix(): path.read_text() for path in folder.rglob("*") if path.is_file()}


def test_every_original_is_copied_before_it_is_rewritten_and_the_copies_are_never_migrated(project, run):
    backup = project / ".bagi-backup" / "content-1"

    assert run(project, "--backup", str(backup))[0] == 0
    code, out, _ = run(project, "--backup", str(backup))

    assert code == 0 and "0 changed, 2 current" in out
    assert files_below(backup) == {"config/SceneConfig.xml": SCENE, "project.xml": MANIFEST}
    assert (project / "config" / "SceneConfig.xml").read_text() == MIGRATED_SCENE


def test_a_copy_that_holds_other_bytes_is_kept_and_an_equal_one_is_not_repeated(project, run):
    backup = project / ".bagi-backup" / "content-1"
    (backup / "config").mkdir(parents=True)
    (backup / "config" / "SceneConfig.xml").write_text("<SceneManager><older/></SceneManager>\n")
    (backup / "project.xml").write_text(MANIFEST)

    assert run(project, "--backup", str(backup))[0] == 0

    assert files_below(backup) == {
        "config/SceneConfig.xml": "<SceneManager><older/></SceneManager>\n",
        "config/SceneConfig.xml.2": SCENE,
        "project.xml": MANIFEST,
    }


def test_a_file_that_cannot_be_backed_up_is_not_touched(project, run, tmp_path):
    taken = tmp_path / "a-file"
    taken.write_text("mine")

    code, _, err = run(project, "--backup", str(taken))

    assert code == 2 and "cannot be backed up" in err
    assert (project / "config" / "SceneConfig.xml").read_text() == SCENE
    assert (project / "project.xml").read_text() == MANIFEST


@pytest.mark.parametrize("mode", ["--check", "--diff"])
def test_a_run_that_writes_nothing_makes_no_copy(project, run, mode):
    run(project, mode, "--backup", str(project / ".bagi-backup"))

    assert not (project / ".bagi-backup").exists()


def test_a_content_version_the_steps_do_not_end_at_changes_nothing(project, run):
    code, _, err = run(project, "--content-version", "3")

    assert code == 2 and "content version 2, not 3" in err
    assert (project / "config" / "SceneConfig.xml").read_text() == SCENE
    assert run(project, "--content-version", "2")[0] == 0


def test_every_folder_below_config_is_content_whatever_its_name(project, run):
    deep = project / "config" / "nodes" / "buildings" / "external"
    deep.mkdir(parents=True)
    (deep / "Card.xml").write_text("<node/>\n")

    assert run(project)[0] == 0

    assert (deep / "Card.xml").read_text() == '<node contentVersion="2"/>\n'


def test_the_real_steps_end_at_the_version_the_engine_reads():
    header = (ENGINE_ROOT / "src" / "Modules" / "BECore" / "Config" / "ContentVersion.h").read_text(encoding="utf-8")
    version = header.split("kContentVersion = ")[1].split(";")[0]

    assert migrate.main([str(ENGINE_ROOT / "tools" / "player" / "projects" / "sample"), "--content-version", version, "--check"]) == 0
