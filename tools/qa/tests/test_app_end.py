"""What only the end of the app shows: its exit code, that it does not exit, and a ThreadSanitizer report in its output, as findings of the session, a replay and a shrink."""

import bagi_qa_repro as repro
import bagi_session
from bagi_qa import QaSession

INC = {"type": "inc"}
EXIT_CODE = 7
SHORT_SHUTDOWN_SECONDS = 0.5


def run(qa_game_exe, out_dir):
    session = QaSession(out_dir, "a charter")
    session.launch(exe=str(qa_game_exe))
    session.act(INC)
    session.finish()
    return session


def test_an_exit_code_is_a_finding_that_replay_and_shrink_see(qa_game_exe, out_dir, tmp_path, monkeypatch):
    monkeypatch.setenv("QA_FAKE_EXIT_CODE", str(EXIT_CODE))
    session = run(qa_game_exe, out_dir)
    (finding,) = session.findings
    assert finding.name == "generic.exit_code" and str(EXIT_CODE) in finding.message and finding.expect is None
    assert [found.name for found in repro.replay(qa_game_exe, session.scenario_path)] == ["generic.exit_code"]
    out = tmp_path / "repro.jsonl"
    shrunk, _ = repro.write_reproduction(qa_game_exe, session.scenario_path, "generic.exit_code", None, out)
    assert out.is_file() and shrunk.finding.name == "generic.exit_code"


def test_an_app_that_had_to_be_killed_is_not_reported_as_its_exit_code(qa_game_exe, out_dir, monkeypatch):
    monkeypatch.setenv("QA_FAKE_HANG_ON_QUIT", "1")
    monkeypatch.setattr(bagi_session, "DEFAULT_SHUTDOWN_TIMEOUT", SHORT_SHUTDOWN_SECONDS)
    session = run(qa_game_exe, out_dir)
    (finding,) = session.findings
    assert (finding.name, finding.message) == ("generic.quit_timeout", "the app did not exit within 0.5 s and was killed")
    assert [found.name for found in repro.replay(qa_game_exe, session.scenario_path)] == ["generic.quit_timeout"]


def test_a_sanitizer_report_is_a_finding_and_the_log_stays(qa_game_exe, out_dir, monkeypatch):
    monkeypatch.setenv("QA_FAKE_TSAN", "1")
    session = run(qa_game_exe, out_dir)
    (finding,) = session.findings
    assert (finding.name, finding.message) == ("generic.thread_sanitizer", "ThreadSanitizer: data race")
    assert "Write of size 4" in (out_dir / "app.log").read_text(encoding="utf-8")
    assert [found.name for found in repro.replay(qa_game_exe, session.scenario_path)] == ["generic.thread_sanitizer"]


def test_a_call_that_loses_the_app_gets_the_exit_code_in_a_replay(qa_game_exe, out_dir, monkeypatch):
    session = run(qa_game_exe, out_dir)
    assert session.findings == []
    header, steps = repro.load_scenario(session.scenario_path)
    monkeypatch.setenv("QA_FAKE_CRASH_AT", "1")
    played = repro.replay_steps(qa_game_exe, header, steps, None)
    crashing = next(index for index, step in enumerate(steps) if step.method == "perform_action")
    assert played.appeared == {"generic.exit_code": crashing}
