"""The report of the fixtures, pulled from a fake receiver."""

import contextlib
import io
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

TESTS = Path(__file__).resolve().parent
sys.path.insert(0, str(TESTS.parent))
sys.path.insert(0, str(TESTS))

import telemetry  # noqa: E402
from fake_receiver import ATTACHMENT, DELETION, TOKEN, FakeReceiver  # noqa: E402

S1, S2, S3 = "1" * 32, "2" * 32, "3" * 32
INSTALLS = ("a" * 32, "b" * 32)
PNG, STATE = b"\x89PNG", b'{"moves":3}'
OLD_BUILD = "| `Demo` | `1.0` | `0.51.0` | `macOS` |"
NEW_BUILD = "| `Demo` | `1.1` | `0.52.0` | `Windows` |"


class ReportTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.folder = Path(temporary.name)
        self.mirror = self.folder / "mirror"
        self.report = self.mirror / "report"
        context = FakeReceiver()
        self.receiver = context.__enter__()
        self.addCleanup(context.__exit__, None, None, None)
        for path in sorted((TESTS / "fixtures").glob("*.jsonl")):
            body = path.read_bytes()
            start = json.loads(body.split(b"\n")[0])
            self.receiver.put(start["stream"], start["index"], body)
        self.receiver.put(S3, 1, PNG, ATTACHMENT)
        self.receiver.put(S3, 2, STATE, ATTACHMENT)
        self.receiver.put(S2, 5, b"not to be taken", ATTACHMENT)

    def run_tool(self, command, *arguments) -> int:
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            return telemetry.main([command, "--mirror", str(self.mirror), *arguments], environ={telemetry.TOKEN_VARIABLE: TOKEN}, cwd=self.folder)

    def pull(self) -> str:
        self.assertEqual(self.run_tool("pull", "--url", self.receiver.url), 0)
        return (self.report / "report.md").read_text(encoding="utf-8")

    def feedback(self, stream, index) -> str:
        return (self.report / "feedback" / f"{stream}-{index}" / "feedback.md").read_text(encoding="utf-8")

    def test_the_numbers_of_each_build(self):
        report = self.pull()
        # sessions, installs, crashed, crash-free, foreground, p95, load, feedback, lost
        self.assertIn(f"{OLD_BUILD} 2 | 1 | 1 | 50.0 % | 60.0 | 30.0 | 2.0 | 1 | 2 |", report)
        self.assertIn(f"{NEW_BUILD} 1 | 1 | 0 | 100.0 % | 100.0 | 10.0 | 3.0 | 1 | 0 |", report)
        self.assertIn(f"{OLD_BUILD} `HintUsed` | 1 |", report)
        self.assertIn(f"{OLD_BUILD} `LevelFinished` | 2 |", report)
        self.assertIn(f"{NEW_BUILD} `LevelFinished` | 1 |", report)
        self.assertIn("0 pieces, 1 lines", report)

    def test_a_feedback_with_its_files(self):
        report = self.pull()
        folder = self.report / "feedback" / f"{S3}-3"
        self.assertEqual((folder / "screenshot.png").read_bytes(), PNG)
        self.assertEqual((folder / "state.json").read_bytes(), STATE)
        self.assertIn("The board froze.\nSecond line.", self.feedback(S3, 3))
        self.assertIn(f"(feedback/{S3}-3/feedback.md)", report)

    def test_a_hostile_feedback_stays_in_its_place(self):
        self.pull()
        folder = self.report / "feedback" / f"{S2}-4"
        self.assertEqual([path.name for path in folder.iterdir()], ["feedback.md"])
        self.assertEqual(list(self.folder.rglob("escaped.txt")), [])
        said = self.feedback(S2, 4)
        self.assertIn("screenshot.png: missing", said)
        self.assertIn("state.json: not sent", said)
        self.assertIn("left out: 1", said)
        self.assertNotIn("\x1b", said)
        # The text block opens and closes with a longer run of backticks than it holds
        block = said.split("## Text\n\n")[1].split("\n\n## Log")[0].split("\n")
        self.assertEqual(block[0], "`````text")
        self.assertEqual(block[-1], "`````")
        self.assertFalse(any(re.match("`{5}", line) for line in block[1:-1]))

    def test_no_install_id_is_written(self):
        self.pull()
        for path in self.report.rglob("*.md"):
            for install in INSTALLS:
                self.assertNotIn(install, path.read_text(encoding="utf-8"))

    def test_damaged_pieces_are_counted_and_deletion_requests_skipped(self):
        start = (TESTS / "fixtures" / "session-c.jsonl").read_bytes().split(b"\n")[0]
        self.receiver.put("4" * 32, 0, b"not a start line\n")
        self.receiver.put("4" * 32, 1, start.replace(b'"version":1', b'"version":2') + b"\n")
        self.receiver.put("4" * 32, 2, b"\xff\xfe\n")
        self.receiver.put("4" * 32, 3, b"")
        self.receiver.put("5" * 32, 0, b'{"install":"' + b"a" * 32 + b'"}\n', DELETION)
        self.receiver.put("6" * 32, 0, start + b"\n" + b"[" * 100_000 + b'\n{"event":"X","data":5}\n{"event":"TelemetrySessionLoaded","data":{"seconds":1e999}}\n')
        report = self.pull()
        self.assertIn("4 pieces, 3 lines", report)

    def test_the_report_is_rebuilt_whole(self):
        self.pull()
        (self.report / "stale.md").write_text("old", encoding="utf-8")
        self.assertEqual(self.run_tool("report"), 0)
        self.assertFalse((self.report / "stale.md").exists())
        self.assertTrue((self.report / "report.md").is_file())

    def test_a_report_needs_a_mirror(self):
        self.assertEqual(self.run_tool("report"), 2)
        self.assertFalse(self.mirror.exists())


if __name__ == "__main__":
    unittest.main()
