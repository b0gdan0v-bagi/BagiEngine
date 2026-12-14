"""The stamp of a project manifest (`project.xml`): no step edits it, and it says "current" only over files that are."""

import pytest
from conftest import ENGINE_ROOT

import migrate

STEP = """
from migrate import step

@step(from_version=1, name="refuse-bad")
def run(doc, ctx):
    for element in doc.find_all(lambda e: e.name == "bad"):
        ctx.fail(element, "cannot")
"""

MANIFEST = '<?xml version="1.0"?>\n<!-- mine -->\n<project name="Game" startScene="Main"{}/>\n'


@pytest.fixture(name="project")
def project_folder(tmp_path):
    root = tmp_path / "game"
    (root / "config").mkdir(parents=True)
    (root / "config" / "SceneConfig.xml").write_text("<SceneManager/>\n")
    return root


@pytest.fixture(name="run")
def run_migrate(tmp_path, capsys):
    steps = tmp_path / "steps"
    steps.mkdir()
    (steps / "s0001_refuse.py").write_text(STEP)

    def run(root, *args):
        code = migrate.main([str(root), *args], engine_steps=steps)
        captured = capsys.readouterr()
        return code, captured.out, captured.err

    return run


@pytest.mark.parametrize("recorded", ["", ' contentVersion="1"'])
def test_an_absent_or_older_version_is_stamped_and_the_rest_of_the_text_stays(project, run, recorded):
    (project / "project.xml").write_text(MANIFEST.format(recorded))

    code, out, _ = run(project)

    assert code == 0 and "1 content file, 1 project manifest: 2 changed" in out
    assert (project / "project.xml").read_text() == MANIFEST.format(' contentVersion="2"')


def test_check_counts_a_manifest_and_writes_nothing(project, run):
    (project / "config" / "SceneConfig.xml").write_text('<SceneManager contentVersion="2"/>\n')
    (project / "project.xml").write_text(MANIFEST.format(""))

    code, out, _ = run(project, "--check")

    assert code == 1 and "project.xml: needs migration (contentVersion absent to 2)" in out
    assert (project / "project.xml").read_text() == MANIFEST.format("")


def test_a_newer_manifest_is_an_error(project, run):
    (project / "project.xml").write_text(MANIFEST.format(' contentVersion="3"'))

    code, _, err = run(project)

    assert code == 2 and "newer than this tool knows" in err
    assert (project / "project.xml").read_text() == MANIFEST.format(' contentVersion="3"')


def test_a_content_file_that_failed_leaves_the_manifest_of_its_project_alone(project, run):
    (project / "config" / "SceneConfig.xml").write_text("<SceneManager><bad/></SceneManager>\n")
    (project / "project.xml").write_text(MANIFEST.format(""))
    other = project.parent / "other"
    (other / "config").mkdir(parents=True)
    (other / "config" / "SceneConfig.xml").write_text("<SceneManager/>\n")
    (other / "project.xml").write_text(MANIFEST.format(""))

    code, _, err = run(project.parent)

    assert code == 2 and "game/project.xml: not stamped" in err
    assert (project / "project.xml").read_text() == MANIFEST.format("")
    assert (other / "project.xml").read_text() == MANIFEST.format(' contentVersion="2"')


def test_another_project_document_is_no_manifest(project, run):
    (project / "project.xml").write_text("<project><build/></project>\n")

    code, out, _ = run(project)

    assert code == 0 and "1 content file: 1 changed" in out
    assert (project / "project.xml").read_text() == "<project><build/></project>\n"


def test_the_sample_project_of_the_engine_is_current():
    assert migrate.main([str(ENGINE_ROOT / "tools" / "player" / "projects" / "sample"), "--check"]) == 0
