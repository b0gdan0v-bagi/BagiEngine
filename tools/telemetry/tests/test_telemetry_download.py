"""The mirror against a fake receiver: what it fetches, what it removes and what it never does."""

import contextlib
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import telemetry  # noqa: E402
import telemetry_receiver  # noqa: E402
from fake_receiver import ATTACHMENT, DELETION, EVENTS, TOKEN, FakeReceiver  # noqa: E402

FIRST = "a" * 32
SECOND = "b" * 32


class DownloadTest(unittest.TestCase):
    def setUp(self):
        self.folder = Path(self.entered(tempfile.TemporaryDirectory()))
        self.mirror = self.folder / "mirror"
        self.receiver = self.entered(FakeReceiver())
        self.output = ""

    def entered(self, context):  # TestCase.enterContext is of 3.11
        value = context.__enter__()
        self.addCleanup(context.__exit__, None, None, None)
        return value

    def run_tool(self, *arguments, token=TOKEN, url=None, mirror=None, command="download") -> int:
        out, err = io.StringIO(), io.StringIO()
        environ = {telemetry.TOKEN_VARIABLE: token} if token else {}
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = telemetry.main([command, "--url", url or self.receiver.url, "--mirror", str(mirror or self.mirror), *arguments],
                                  environ=environ, cwd=self.folder)
        self.output = out.getvalue() + err.getvalue()
        self.assertNotIn(TOKEN, self.output)
        return code

    def files(self) -> list[str]:
        return sorted(path.relative_to(self.folder).as_posix() for path in self.folder.rglob("*") if path.is_file())

    def filled(self):
        self.receiver.put(FIRST, 0, b"first\n")
        self.receiver.put(FIRST, 1, b"\x89PNG", ATTACHMENT)
        self.receiver.put(SECOND, 0, b"{}\n", DELETION)
        self.assertEqual(self.run_tool(), 0, self.output)
        self.receiver.requests.clear()

    def test_every_piece_is_stored_once_by_its_type(self):
        self.filled()
        self.assertEqual(self.files(), ["mirror/.bagi-telemetry-mirror", f"mirror/streams/{FIRST}/0.jsonl", f"mirror/streams/{FIRST}/1.bin",
                                        f"mirror/streams/{SECOND}/0.json"])
        self.assertEqual((self.mirror / "streams" / FIRST / "1.bin").read_bytes(), b"\x89PNG")
        self.assertEqual(self.run_tool(), 0, self.output)
        self.assertEqual(self.receiver.piece_requests(), [])

    def test_a_piece_is_stored_when_the_replace_is_refused_for_a_moment(self):
        real, refused = os.replace, []

        def replace(source, target):
            if not refused:
                refused.append(target)
                raise PermissionError("a scanner holds the piece")
            real(source, target)

        with mock.patch("os.replace", replace):
            telemetry_receiver.Mirror(self.mirror).store(FIRST, 0, b"first\n", ".jsonl")
        self.assertEqual(len(refused), 1)
        self.assertEqual(self.files(), [f"mirror/streams/{FIRST}/0.jsonl"])

    def test_what_is_no_longer_listed_goes_with_the_report(self):
        self.filled()
        report = self.mirror / "report"
        report.mkdir()
        (report / "report.md").write_text("said by both streams", encoding="utf-8")
        del self.receiver.streams[SECOND]
        self.assertEqual(self.run_tool(), 0, self.output)
        self.assertFalse((self.mirror / "streams" / SECOND).exists())
        self.assertFalse(report.exists())
        del self.receiver.streams[FIRST][1]
        self.assertEqual(self.run_tool(), 0, self.output)
        self.assertEqual(self.files(), ["mirror/.bagi-telemetry-mirror", f"mirror/streams/{FIRST}/0.jsonl"])

    def test_the_report_stays_while_nothing_goes(self):
        self.filled()
        (self.mirror / "report").mkdir()
        self.assertEqual(self.run_tool(), 0, self.output)
        self.assertTrue((self.mirror / "report").is_dir())

    def test_a_failed_or_damaged_listing_removes_nothing(self):
        self.filled()
        before = self.files()
        self.receiver.streams.clear()
        cut = b'{"streams": [{"id": "' + FIRST.encode()
        for status, body in ((500, None), (404, None), (200, b"<html>"), (200, cut), (200, b"[]"), (200, b'{"streams": {}}'),
                             (200, b"[" * 100_000), (200, b'{"streams": ["x"]}'), (200, b'{"streams": [{"id": 5, "pieces": []}]}')):
            self.receiver.listing_status, self.receiver.listing_body = status, body
            self.assertEqual(self.run_tool(), 1, (status, body and body[:60]))
            self.assertEqual(self.files(), before)

    def test_a_listing_that_broke_off_removes_nothing(self):
        self.filled()
        before = self.files()
        # What arrived reads as a listing of nothing
        self.receiver.listing_body, self.receiver.listing_cut = b'{"streams": []}', 10
        self.assertEqual(self.run_tool(), 1)
        self.assertEqual(self.files(), before)

    def test_a_hostile_id_or_index_writes_nothing(self):
        self.filled()
        before = self.files()
        hostile = ["../../escaped", "A" * 32, "a" * 31, "a" * 32 + "/x", "..", ""]
        streams = [{"id": stream, "pieces": [0]} for stream in hostile]
        streams.append({"id": "c" * 32, "pieces": [-1, "0", "../x", 1.5, True, 2**40, None]})
        self.receiver.listing_body = json.dumps({"streams": streams}).encode()
        self.assertEqual(self.run_tool(), 1)
        self.assertEqual(self.files(), before)
        self.assertEqual(self.receiver.piece_requests(), [])

    def test_a_piece_that_is_gone_is_skipped(self):
        self.receiver.put(FIRST, 0, b"first\n")
        self.receiver.put(FIRST, 1, b"second\n")
        self.receiver.gone.add((FIRST, 0))
        self.assertEqual(self.run_tool(), 0, self.output)
        self.assertEqual(sorted(path.name for path in (self.mirror / "streams" / FIRST).iterdir()), ["1.jsonl"])

    def test_an_unusable_piece_is_not_stored_and_the_others_are(self):
        self.receiver.put(FIRST, 0, b"x" * (telemetry_receiver.MAX_PIECE_BYTES + 1), ATTACHMENT)
        self.receiver.put(FIRST, 1, b"<html>", "text/html")
        self.receiver.put(FIRST, 2, b"kept\n", EVENTS)
        self.assertEqual(self.run_tool(), 1)
        self.assertEqual(sorted(path.name for path in (self.mirror / "streams" / FIRST).iterdir()), ["2.jsonl"])

    def test_a_piece_that_cannot_be_read_hides_no_other_and_no_report(self):
        for stream in (FIRST, SECOND, "c" * 32):
            self.receiver.put(stream, 0, b"{}\n")
        self.receiver.failing.add((SECOND, 0))
        self.assertEqual(self.run_tool(command="pull"), 1)
        self.assertIn(f"piece 0 of stream {SECOND}: HTTP 500", self.output)
        self.assertTrue((self.mirror / "report" / "report.md").is_file())
        self.assertEqual(sorted(path.name for path in (self.mirror / "streams").iterdir()), [FIRST, "c" * 32])

    def test_a_receiver_that_fails_every_piece_is_not_asked_for_all_of_them(self):
        for index in range(3 * telemetry_receiver.MAX_FAILURES_IN_A_ROW):
            self.receiver.put(FIRST, index, b"{}\n")
            self.receiver.failing.add((FIRST, index))
        self.assertEqual(self.run_tool(), 1)
        self.assertEqual(len(self.receiver.piece_requests()), telemetry_receiver.MAX_FAILURES_IN_A_ROW)

    def test_a_failed_listing_leaves_the_report_of_the_mirror(self):
        self.filled()
        self.receiver.listing_status = 500
        self.assertEqual(self.run_tool(command="pull"), 1)
        self.assertTrue((self.mirror / "report" / "report.md").is_file())

    def test_a_redirect_is_refused_and_the_token_goes_nowhere_else(self):
        other = self.entered(FakeReceiver())
        self.receiver.redirect_to = other.url
        self.assertEqual(self.run_tool(), 1)
        self.assertIn("redirect", self.output)
        self.assertEqual(other.requests, [])

    def test_a_refused_token_is_not_printed(self):
        self.assertEqual(self.run_tool(token=TOKEN + "-wrong"), 1)
        self.assertEqual(self.run_tool(token=TOKEN + " spaced"), 2)

    def test_settings_that_cannot_be_used(self):
        self.assertEqual(self.run_tool(token=None), 2)
        for url in ("http://example.invalid/t", "ftp://127.0.0.1/t", "https://user:secret@example.invalid/t",
                    "https://example.invalid/t?token=secret"):
            self.assertEqual(self.run_tool(url=url), 2, url)
            self.assertNotIn("secret", self.output)
        self.assertEqual(self.receiver.requests, [])

    def test_the_address_and_the_token_of_the_env_file(self):
        (self.folder / ".env").write_text(f"{telemetry.URL_VARIABLE}={self.receiver.url}\n{telemetry.TOKEN_VARIABLE}={TOKEN}\n", encoding="utf-8")
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(telemetry.main(["download", "--mirror", str(self.mirror)], environ={}, cwd=self.folder), 0)
        self.assertEqual(self.receiver.authorizations, [f"Bearer {TOKEN}"])

    def test_a_folder_without_the_marker_is_not_touched(self):
        stream = self.mirror / "streams" / SECOND
        stream.mkdir(parents=True)
        (stream / "0.jsonl").write_bytes(b"someone's\n")
        self.receiver.put(FIRST, 0, b"first\n")
        self.assertEqual(self.run_tool(), 2)
        self.assertEqual(self.files(), [f"mirror/streams/{SECOND}/0.jsonl"])

    def test_the_mirror_of_another_address_is_not_touched(self):
        self.filled()
        before = self.files()
        other = self.entered(FakeReceiver())
        self.assertEqual(self.run_tool(url=other.url), 2)
        self.assertEqual(self.files(), before)

    def test_no_mirror_inside_a_repository(self):
        (self.folder / "checkout" / ".git").mkdir(parents=True)
        self.assertEqual(self.run_tool(mirror=self.folder / "checkout" / "data"), 2)
        self.assertFalse((self.folder / "checkout" / "data").exists())


if __name__ == "__main__":
    unittest.main()
