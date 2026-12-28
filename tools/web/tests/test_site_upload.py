"""Tests of tools/web/site_upload.py: the tar, the sha256, the token, the Drive upload and the older PUT, against a server on port 0 of 127.0.0.1 in a thread.

No network and no real site. Every exception a test provokes goes through `refused()`, and `tearDown` looks for the marker of the test
token in the text and the `repr` of each of them and in everything the module printed."""

import contextlib
import errno
import gzip
import hashlib
import http.client
import http.server
import io
import json
import os
import socket
import ssl
import subprocess
import sys
import tarfile
import tempfile
import threading
import unittest
import unittest.mock
from pathlib import Path

import web_fixtures  # noqa: F401  (puts tools/web on sys.path)
import site_upload

SITE = "engine.example.dev"
PAGE = "demo"
MARKER = "TOKENMARKER7f3a"
TOKEN = f"{MARKER}-abc123"
SHA = hashlib.sha256(b"x").hexdigest()
TLS_DATA = Path(__file__).resolve().parents[3] / "tests" / "BECore" / "Tls" / "data"
# how long a "hang" server holds a request without an answer
HANG_SECONDS = 10
# The client's timeout against such a server, below the hold. It bounds the connect too, and a connect that times out is tried again,
# so it leaves a loaded machine the time to make one.
ANSWER_TIMEOUT_SECONDS = 3


class SiteHandler(http.server.BaseHTTPRequestHandler):
    """Records the request and answers as `server.script` says: `mode` is `read` (read the body, then answer), `early` (answer at once and
    close with the body unread), `drop` (close without an answer) or `hang` (read the body and never answer until `server.release` is set).
    Each `(mode, status)` of `server.script` serves one request, in order; after them `server.mode` and `server.status` do."""

    def do_PUT(self) -> None:
        self.handle_request()

    def do_POST(self) -> None:
        self.handle_request()

    def handle_request(self) -> None:
        server = self.server
        length = int(self.headers.get("Content-Length", "0"))
        record = {"method": self.command, "path": self.path, "headers": {key.lower(): value for key, value in self.headers.items()}}
        server.requests.append(record)
        server.recorded.set()
        mode, status = server.script.pop(0) if server.script else (server.mode, server.status)
        if mode == "read":
            record["body"] = self.rfile.read(length)
        elif mode == "drop":
            return
        elif mode == "hang":
            record["body"] = self.rfile.read(length)
            server.release.wait(HANG_SECONDS)
            return
        body = server.answer
        self.send_response(status)
        for name, value in server.extra_headers.items():
            self.send_header(name, value)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)
        self.close_connection = True

    def log_message(self, *args) -> None:
        pass


class RecordingServer(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, tls: ssl.SSLContext | None = None) -> None:
        super().__init__(("127.0.0.1", 0), SiteHandler)
        if tls is not None:
            self.socket = tls.wrap_socket(self.socket, server_side=True)
        self.requests: list[dict] = []
        self.mode = "read"
        self.status = 200
        self.script: list[tuple[str, int]] = []
        self.answer = b"{}"
        self.extra_headers: dict[str, str] = {}
        self.release = threading.Event()
        # a client that gives up at its own timeout can be ahead of the server's thread: wait for this before counting requests
        self.recorded = threading.Event()

    @property
    def port(self) -> int:
        return self.server_address[1]

    def answers(self, status: int, payload=None, raw: bytes | None = None) -> None:
        self.status = status
        self.answer = raw if raw is not None else json.dumps(payload if payload is not None else {}).encode()


class SiteUploadTestCase(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = Path(tempfile.mkdtemp(prefix="site-upload-"))
        self.addCleanup(self.rmtree, self.temp)
        self.raised: list[BaseException] = []
        self.printed = io.StringIO()
        stack = contextlib.ExitStack()
        stack.enter_context(contextlib.redirect_stdout(self.printed))
        stack.enter_context(contextlib.redirect_stderr(self.printed))
        self.addCleanup(stack.close)

    @staticmethod
    def rmtree(path: Path) -> None:
        import shutil
        shutil.rmtree(path, ignore_errors=True)

    def tearDown(self) -> None:
        for error in self.raised:
            self.assertNotIn(MARKER, str(error))
            self.assertNotIn(MARKER, repr(error))
            self.assertNotIn(MARKER, repr(error.args))
        self.assertNotIn(MARKER, self.printed.getvalue())

    def refused(self, call, *args, **kwargs) -> site_upload.UploadError:
        with self.assertRaises(site_upload.UploadError) as caught:
            call(*args, **kwargs)
        self.raised.append(caught.exception)
        return caught.exception

    def start_server(self, tls: ssl.SSLContext | None = None) -> RecordingServer:
        server = RecordingServer(tls)
        thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.01}, daemon=True)
        thread.start()

        def stop() -> None:
            server.release.set()
            server.shutdown()
            server.server_close()
            thread.join(5)

        self.addCleanup(stop)
        return server

    def connector(self, server: RecordingServer, hosts: list[str] | None = None):
        def connect(host: str, timeout: float) -> http.client.HTTPConnection:
            if hosts is not None:
                hosts.append(host)
            return http.client.HTTPConnection("127.0.0.1", server.port, timeout=timeout)
        return connect

    def make_package(self, name: str = "dist") -> Path:
        dist = self.temp / name
        (dist / "icons").mkdir(parents=True)
        (dist / "index.html").write_bytes(b"<html></html>\n")
        (dist / "manifest.json").write_bytes(b'{"game": "BagiFake", "files": {}}\n')
        (dist / "BagiFake.wasm").write_bytes(bytes(range(256)) * 40)
        (dist / "icons" / "icon-192.png").write_bytes(b"\x89PNG fake")
        return dist

    def tar_of(self, dist: Path, size_hint: int = 0) -> tuple[Path, str]:
        if size_hint:
            (dist / "big.bin").write_bytes(os.urandom(size_hint))
        tar_path = self.temp / "package.tar"
        site_upload.build_tar(dist, tar_path)
        return tar_path, site_upload.file_sha256(tar_path)


class BuildTarTest(SiteUploadTestCase):
    def test_files_sit_at_the_root_and_a_folder_keeps_its_name(self) -> None:
        dist = self.make_package()
        tar_path = self.temp / "package.tar"
        count = site_upload.build_tar(dist, tar_path)
        with tarfile.open(tar_path) as tar:
            members = {member.name: member for member in tar.getmembers()}
            self.assertEqual(sorted(members), ["BagiFake.wasm", "icons", "icons/icon-192.png", "index.html", "manifest.json"])
            self.assertTrue(members["icons"].isdir())
            self.assertEqual(tar.extractfile("index.html").read(), b"<html></html>\n")
            self.assertEqual(tar.extractfile("icons/icon-192.png").read(), b"\x89PNG fake")
        self.assertEqual(count, 4)

    def test_it_is_a_plain_uncompressed_tar_with_owner_zero(self) -> None:
        dist = self.make_package()
        tar_path = self.temp / "package.tar"
        site_upload.build_tar(dist, tar_path)
        self.assertFalse(tar_path.read_bytes()[:2] == b"\x1f\x8b")
        with tarfile.open(tar_path) as tar:
            for member in tar.getmembers():
                self.assertEqual((member.uid, member.gid, member.uname, member.gname), (0, 0, "", ""), member.name)

    def test_macos_attribute_files_are_left_out_at_every_depth(self) -> None:
        dist = self.make_package()
        (dist / "._index.html").write_bytes(b"x")
        (dist / ".DS_Store").write_bytes(b"x")
        (dist / "icons" / "._icon-192.png").write_bytes(b"x")
        (dist / "icons" / ".DS_Store").write_bytes(b"x")
        tar_path = self.temp / "package.tar"
        site_upload.build_tar(dist, tar_path)
        with tarfile.open(tar_path) as tar:
            self.assertEqual(sorted(tar.getnames()), ["BagiFake.wasm", "icons", "icons/icon-192.png", "index.html", "manifest.json"])

    @unittest.skipUnless(hasattr(os, "symlink") and os.name != "nt", "needs symbolic links")
    def test_a_symlink_is_refused_and_named(self) -> None:
        dist = self.make_package()
        (dist / "icons" / "link.png").symlink_to(dist / "index.html")
        error = self.refused(site_upload.build_tar, dist, self.temp / "package.tar")
        self.assertIn("link.png", str(error))

    @unittest.skipUnless(hasattr(os, "mkfifo"), "needs a named pipe")
    def test_another_kind_of_file_is_refused_and_named(self) -> None:
        dist = self.make_package()
        os.mkfifo(dist / "pipe")
        error = self.refused(site_upload.build_tar, dist, self.temp / "package.tar")
        self.assertIn("pipe", str(error))

    def test_a_missing_folder_is_refused(self) -> None:
        self.refused(site_upload.build_tar, self.temp / "nothing", self.temp / "package.tar")

    def test_sha256_is_the_digest_of_the_file(self) -> None:
        path = self.temp / "data.bin"
        path.write_bytes(os.urandom(3 * site_upload.PIECE_BYTES + 5))
        self.assertEqual(site_upload.file_sha256(path), hashlib.sha256(path.read_bytes()).hexdigest())


class ReadTarTest(SiteUploadTestCase):
    def archive(self, *members: tuple[str, bytes | None], links: tuple[tuple[str, bytes], ...] = ()) -> Path:
        """A tar with a file per (name, content), a folder for the content None, and a link or another type per (name, type)."""
        path = self.temp / "made.tar"
        with tarfile.open(path, "w", format=tarfile.USTAR_FORMAT) as tar:
            for name, content in members:
                info = tarfile.TarInfo(name)
                info.type = tarfile.DIRTYPE if content is None else tarfile.REGTYPE
                info.size = len(content or b"")
                tar.addfile(info, None if content is None else io.BytesIO(content))
            for name, kind in links:
                info = tarfile.TarInfo(name)
                info.type, info.linkname = kind, "/etc/hosts"
                tar.addfile(info)
        return path

    def test_the_files_of_a_built_tar_come_back_and_its_manifest_is_read(self) -> None:
        dist = self.make_package()
        tar_path, _ = self.tar_of(dist)
        self.assertEqual(site_upload.tar_manifest(tar_path), {"game": "BagiFake", "files": {}})
        self.assertEqual(site_upload.extract_tar(tar_path, self.temp / "out"), 4)
        files = {path.relative_to(dist).as_posix(): path.read_bytes() for path in dist.rglob("*") if path.is_file()}
        out = self.temp / "out"
        self.assertEqual({path.relative_to(out).as_posix(): path.read_bytes() for path in out.rglob("*") if path.is_file()}, files)

    def test_a_member_that_is_not_a_plain_file_or_folder_inside_refuses_the_whole_tar_before_anything_is_written(self) -> None:
        good = ("index.html", b"x")
        cases = {name: self.archive_arguments((good, (name, b"y"))) for name in
                 ("../up", "a/../../up", "/absolute", "a//b", "./a", "a\\b", "C:up")}
        cases["twice"] = self.archive_arguments((good, good))
        cases["inside a file"] = self.archive_arguments((good, ("index.html/more", b"y")))
        for name, kind in (("a symbolic link", tarfile.SYMTYPE), ("a hard link", tarfile.LNKTYPE), ("a pipe", tarfile.FIFOTYPE)):
            cases[name] = ((good,), (("link", kind),))
        for name, (members, links) in cases.items():
            with self.subTest(name):
                tar_path = self.archive(*members, links=links)
                self.refused(site_upload.extract_tar, tar_path, self.temp / "out")
                self.assertEqual(sorted(path.name for path in self.temp.iterdir()), ["made.tar"])

    @staticmethod
    def archive_arguments(members: tuple) -> tuple:
        return members, ()

    def test_a_manifest_that_is_not_one_small_json_object_is_refused(self) -> None:
        cases = {
            "none": [("index.html", b"x")],
            "two": [("manifest.json", b"{}"), ("manifest.json", b"{}")],
            "a folder": [("manifest.json", None)],
            "too long": [("manifest.json", b" " * site_upload.MAX_MANIFEST_BYTES + b"{}")],
            "not JSON": [("manifest.json", b"{")],
            "a list": [("manifest.json", b"[]")],
        }
        for name, members in cases.items():
            with self.subTest(name):
                self.refused(site_upload.tar_manifest, self.archive(*members))

    def test_a_compressed_a_cut_and_a_missing_tar_are_refused(self) -> None:
        tar_path, _ = self.tar_of(self.make_package(), size_hint=64 * 1024)
        packed = self.temp / "package.tar.gz"
        packed.write_bytes(gzip.compress(tar_path.read_bytes()))
        cut = self.temp / "cut.tar"
        cut.write_bytes(tar_path.read_bytes()[:20000])
        for path in (packed, cut, self.temp / "nothing.tar"):
            with self.subTest(path.name):
                self.refused(site_upload.extract_tar, path, self.temp / f"out-{path.name}")
        self.refused(site_upload.tar_manifest, packed)


class UploadPutTest(SiteUploadTestCase):
    def upload(self, server: RecordingServer, tar_path: Path, sha: str, **kwargs):
        kwargs.setdefault("sleep", self.slept.append)
        return site_upload.upload_put(SITE, PAGE, tar_path, sha, TOKEN, connect=self.connector(server, kwargs.pop("hosts", None)), **kwargs)

    def setUp(self) -> None:
        super().setUp()
        self.slept: list[float] = []

    def test_the_request_carries_the_contract_and_the_tar_unchanged(self) -> None:
        server = self.start_server()
        server.answers(200, {"page": PAGE, "game": "BagiFake", "bytes": 1})
        tar_path, sha = self.tar_of(self.make_package(), size_hint=3 * site_upload.PIECE_BYTES + 17)
        hosts: list[str] = []
        answer = self.upload(server, tar_path, sha, hosts=hosts)
        self.assertEqual(answer, {"page": PAGE, "game": "BagiFake", "bytes": 1})
        self.assertEqual(hosts, [SITE])
        (request,) = server.requests
        self.assertEqual((request["method"], request["path"]), ("PUT", f"/api/v1/builds/{PAGE}"))
        headers = request["headers"]
        self.assertEqual(headers["authorization"], f"Bearer {TOKEN}")
        self.assertEqual(headers["content-type"], "application/x-tar")
        self.assertEqual(headers["content-length"], str(tar_path.stat().st_size))
        self.assertEqual(headers["x-content-sha256"], hashlib.sha256(request["body"]).hexdigest())
        self.assertEqual(headers["x-content-sha256"], sha)
        self.assertNotIn("transfer-encoding", headers)
        self.assertNotIn("x-expected-access", headers, "no access given, no header: an older caller is unchanged")
        self.assertEqual(request["body"], tar_path.read_bytes())

    def test_an_apk_goes_to_the_app_path_with_its_own_type(self) -> None:
        server = self.start_server()
        server.answers(200, {"page": PAGE, "versionCode": 7})
        apk = self.temp / "Game.apk"
        apk.write_bytes(b"PK\x03\x04" + os.urandom(1000))
        answer = self.upload(server, apk, site_upload.file_sha256(apk), kind=site_upload.APP, access="approved")
        self.assertEqual(answer["versionCode"], 7)
        (request,) = server.requests
        self.assertEqual((request["method"], request["path"]), ("PUT", f"/api/v1/apps/{PAGE}"))
        self.assertEqual(request["headers"]["content-type"], "application/vnd.android.package-archive")
        self.assertEqual(request["headers"]["x-expected-access"], "approved")
        self.assertEqual(request["body"], apk.read_bytes())

    def test_a_macos_app_zip_goes_to_the_app_path_as_a_zip(self) -> None:
        server = self.start_server()
        server.answers(200, {"page": PAGE, "versionName": "1.2"})
        app_zip = self.temp / "Game-macos.zip"
        app_zip.write_bytes(b"PK\x03\x04" + os.urandom(1000))
        sha = site_upload.file_sha256(app_zip)
        answer = self.upload(server, app_zip, sha, kind=site_upload.MACOS_APP, access="approved")
        self.assertEqual(answer["versionName"], "1.2")
        (request,) = server.requests
        self.assertEqual((request["method"], request["path"]), ("PUT", f"/api/v1/apps/{PAGE}"))
        self.assertEqual(request["headers"]["content-type"], "application/zip")
        self.assertEqual(request["headers"]["x-expected-access"], "approved")
        self.assertEqual(request["headers"]["x-content-sha256"], sha)
        self.assertEqual(request["body"], app_zip.read_bytes())

    def test_the_refusal_of_a_macos_app_zip_is_an_error_with_the_status_and_the_detail(self) -> None:
        server = self.start_server()
        server.answers(415, {"detail": "not an accepted type"})
        app_zip = self.temp / "Game-macos.zip"
        app_zip.write_bytes(b"PK\x03\x04")
        error = self.refused(self.upload, server, app_zip, site_upload.file_sha256(app_zip), kind=site_upload.MACOS_APP)
        self.assertIn("415", str(error))
        self.assertIn("not an accepted type", str(error))

    def test_an_owner_page_is_named_in_the_header(self) -> None:
        server = self.start_server()
        server.answers(200, {"page": PAGE})
        tar_path, sha = self.tar_of(self.make_package())
        self.upload(server, tar_path, sha, access="owner")
        (request,) = server.requests
        self.assertEqual(request["headers"]["x-expected-access"], "owner")

    def test_each_refusal_is_an_error_with_the_status_and_the_detail(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        for status in (400, 401, 404, 408, 409, 411, 413, 422, 503, 507):
            with self.subTest(status=status):
                server = self.start_server()
                server.answers(status, {"detail": f"detail of {status}"})
                error = self.refused(self.upload, server, tar_path, sha)
                self.assertIn(str(status), str(error))
                self.assertIn(f"detail of {status}", str(error))

    def test_an_answer_without_json_gives_no_detail(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        for raw in (b"<html>Bad gateway</html>", b"", b'["detail"]', b'{"detail": 5}', b'{"detail": "   "}'):
            with self.subTest(raw=raw):
                server = self.start_server()
                server.answers(502, raw=raw)
                error = self.refused(self.upload, server, tar_path, sha)
                self.assertIn("502", str(error))
                self.assertIn(site_upload.NO_DETAIL, str(error))
                self.assertNotIn("Bad gateway", str(error))

    def test_a_long_detail_is_cut_and_control_characters_are_gone(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        server = self.start_server()
        server.answers(422, {"detail": "first\nsecond\x1b[31m\r\x00 " + "x" * 5000})
        text = str(self.refused(self.upload, server, tar_path, sha))
        self.assertLess(len(text), 500)
        self.assertTrue(text.isprintable(), repr(text))
        self.assertIn("first second", text)

    def test_a_detail_that_quotes_the_token_does_not_leak_it(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        server = self.start_server()
        server.answers(401, {"detail": f"bad token {TOKEN}"})
        text = str(self.refused(self.upload, server, tar_path, sha))
        self.assertIn("bad token", text)
        self.assertNotIn(TOKEN, text)

    def test_a_200_that_is_no_json_object_is_an_error(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        for raw in (b"ok", b"", b"[1]"):
            with self.subTest(raw=raw):
                server = self.start_server()
                server.answers(200, raw=raw)
                self.refused(self.upload, server, tar_path, sha)

    def test_a_redirect_is_not_followed_and_the_token_goes_nowhere_else(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        elsewhere = self.start_server()
        server = self.start_server()
        server.answers(301, {"detail": "moved"})
        server.extra_headers["Location"] = f"http://127.0.0.1:{elsewhere.port}/api/v1/builds/{PAGE}"
        error = self.refused(self.upload, server, tar_path, sha)
        self.assertIn("301", str(error))
        self.assertEqual(elsewhere.requests, [])

    def test_an_answer_before_the_body_ends_is_reported_not_a_broken_pipe(self) -> None:
        # A few MB, so the sending cannot finish before the site has answered and closed with the body unread
        tar_path, sha = self.tar_of(self.make_package(), size_hint=24 * site_upload.PIECE_BYTES)
        told = 0
        for _ in range(5):
            server = self.start_server()
            server.mode = "early"
            server.answers(401, {"detail": "wrong token"})
            error = self.refused(self.upload, server, tar_path, sha)
            if sys.platform == "win32" and "broke while sending" in str(error):
                continue  # Windows drops an answer that was received but not read yet when the reset of the closed connection arrives
            self.assertIn("401", str(error))
            self.assertIn("wrong token", str(error))
            told += 1
        if told == 0:
            self.skipTest("Windows dropped the answer every time")

    def test_a_tls_1_3_upload_is_not_cut_by_the_records_after_the_handshake(self) -> None:
        # TLS 1.3 sends session tickets after the handshake: the socket is readable although the site has answered nothing
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.minimum_version = ssl.TLSVersion.TLSv1_3
        tls.load_cert_chain(TLS_DATA / "localhost.pem", TLS_DATA / "localhost.key")
        client = ssl.create_default_context(cafile=str(TLS_DATA / "test-ca.pem"))
        client.check_hostname = False
        client.verify_flags &= ~ssl.VERIFY_X509_STRICT  # the test CA has no Authority Key Identifier
        server = self.start_server(tls)
        server.answers(200, {"page": PAGE})
        tar_path, sha = self.tar_of(self.make_package(), size_hint=8 * 1024 * 1024)
        connect = lambda host, timeout: http.client.HTTPSConnection("127.0.0.1", server.port, timeout=timeout, context=client)  # noqa: E731
        answer = site_upload.upload_put(SITE, PAGE, tar_path, sha, TOKEN, connect=connect, timeout=20)
        self.assertEqual(answer, {"page": PAGE})
        self.assertEqual(server.requests[0]["body"], tar_path.read_bytes())

    def test_a_site_that_never_answers_ends_at_the_timeout(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        server = self.start_server()
        server.mode = "hang"
        error = self.refused(self.upload, server, tar_path, sha, timeout=ANSWER_TIMEOUT_SECONDS)
        self.assertIn(f"did not answer within {ANSWER_TIMEOUT_SECONDS} s", str(error))

    def test_a_site_that_drops_the_connection_without_an_answer_is_an_error(self) -> None:
        tar_path, sha = self.tar_of(self.make_package(), size_hint=24 * site_upload.PIECE_BYTES)
        server = self.start_server()
        server.mode = "drop"
        error = self.refused(self.upload, server, tar_path, sha)
        self.assertRegex(str(error), "broke|no answer")

    def test_a_site_that_cannot_be_reached_is_an_error(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        connect = lambda host, timeout: http.client.HTTPConnection("127.0.0.1", port, timeout=timeout)  # noqa: E731
        error = self.refused(site_upload.upload_put, SITE, PAGE, tar_path, sha, TOKEN, connect=connect, sleep=self.slept.append)
        self.assertIn("connect", str(error))
        self.assertEqual(self.slept, list(site_upload.RETRY_WAIT_SECONDS), "a refused connection is tried again")

    def test_a_site_being_deployed_is_tried_again_with_the_whole_file_each_time(self) -> None:
        tar_path, sha = self.tar_of(self.make_package(), size_hint=2 * site_upload.PIECE_BYTES + 5)
        for status in (502, 503, 504):
            with self.subTest(status=status):
                self.slept.clear()
                server = self.start_server()
                server.script = [("read", status)]
                server.answers(200, {"page": PAGE})
                hosts: list[str] = []
                self.assertEqual(self.upload(server, tar_path, sha, hosts=hosts), {"page": PAGE})
                self.assertEqual(len(server.requests), 2)
                self.assertEqual(hosts, [SITE, SITE], "each try is a new connection")
                for request in server.requests:
                    self.assertEqual(request["body"], tar_path.read_bytes())
                    self.assertEqual(request["headers"]["x-content-sha256"], sha)
                self.assertEqual(self.slept, [site_upload.RETRY_WAIT_SECONDS[0]])

    def test_a_502_before_the_body_is_read_is_tried_again(self) -> None:
        tar_path, sha = self.tar_of(self.make_package(), size_hint=24 * site_upload.PIECE_BYTES)
        server = self.start_server()
        server.script = [("early", 502)]
        server.answers(200, {"page": PAGE})
        self.assertEqual(self.upload(server, tar_path, sha), {"page": PAGE})
        self.assertEqual(len(server.requests), 2)
        self.assertEqual(server.requests[1]["body"], tar_path.read_bytes())

    def test_a_connection_that_broke_or_was_refused_is_tried_again(self) -> None:
        tar_path, sha = self.tar_of(self.make_package(), size_hint=24 * site_upload.PIECE_BYTES)
        server = self.start_server()
        server.script = [("drop", 200), ("drop", 200)]
        server.answers(200, {"page": PAGE})
        self.assertEqual(self.upload(server, tar_path, sha), {"page": PAGE})
        self.assertEqual(len(server.requests), 3)
        self.assertEqual(server.requests[2]["body"], tar_path.read_bytes())
        self.assertEqual(self.slept, list(site_upload.RETRY_WAIT_SECONDS[:2]))

        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            closed = probe.getsockname()[1]
        self.slept.clear()
        ports = [closed, server.port]
        connect = lambda host, timeout: http.client.HTTPConnection("127.0.0.1", ports.pop(0), timeout=timeout)  # noqa: E731
        server.requests.clear()
        answer = site_upload.upload_put(SITE, PAGE, tar_path, sha, TOKEN, connect=connect, sleep=self.slept.append)
        self.assertEqual(answer, {"page": PAGE})
        self.assertEqual(len(server.requests), 1)
        self.assertEqual(self.slept, [site_upload.RETRY_WAIT_SECONDS[0]])

    def test_a_site_that_stays_down_gives_the_last_error_after_the_tries(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        server = self.start_server()
        server.answers(502, {"detail": f"bad gateway {TOKEN}"})
        error = self.refused(self.upload, server, tar_path, sha)
        tries = len(site_upload.RETRY_WAIT_SECONDS) + 1
        self.assertEqual(len(server.requests), tries)
        self.assertIn("(502): bad gateway", str(error))
        self.assertIn(f"after {tries} tries", str(error))
        self.assertNotIn(TOKEN, str(error))
        self.assertEqual(self.slept, list(site_upload.RETRY_WAIT_SECONDS))
        self.assertNotIn(TOKEN, self.printed.getvalue(), "the line of each try holds no token")
        self.assertIn("trying again in 5 s", self.printed.getvalue())

    def test_the_waits_add_up_to_about_two_minutes(self) -> None:
        self.assertTrue(110 <= sum(site_upload.RETRY_WAIT_SECONDS) <= 130, site_upload.RETRY_WAIT_SECONDS)

    def test_no_waits_means_one_try(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        server = self.start_server()
        server.answers(502)
        error = self.refused(self.upload, server, tar_path, sha, retry_waits=())
        self.assertEqual(len(server.requests), 1)
        self.assertEqual(self.slept, [])
        self.assertNotIn("tries", str(error))

    def test_a_refusal_that_a_new_try_cannot_change_is_not_tried_again(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        for status in (400, 401, 404, 408, 409, 413, 422, 500, 507):
            with self.subTest(status=status):
                server = self.start_server()
                server.answers(status, {"detail": f"detail of {status}"})
                error = self.refused(self.upload, server, tar_path, sha)
                self.assertEqual(len(server.requests), 1)
                self.assertIn(f"detail of {status}", str(error))
        self.assertEqual(self.slept, [])

    def test_a_timeout_is_not_tried_again(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())
        server = self.start_server()
        server.mode = "hang"
        self.refused(self.upload, server, tar_path, sha, timeout=ANSWER_TIMEOUT_SECONDS)
        self.assertTrue(server.recorded.wait(10), "the request never reached the server")
        self.assertEqual(len(server.requests), 1)
        self.assertEqual(self.slept, [])

    def test_bad_arguments_are_refused_before_a_connection_is_made(self) -> None:
        tar_path, sha = self.tar_of(self.make_package())

        def never(host, timeout):
            raise AssertionError("connected")

        cases = {
            "page": (SITE, "Demo/../x", tar_path, sha, TOKEN),
            "sha": (SITE, PAGE, tar_path, "ABC", TOKEN),
            "token": (SITE, PAGE, tar_path, sha, f"{MARKER}\r\nX-Evil: 1"),
            "file": (SITE, PAGE, self.temp / "missing.tar", sha, TOKEN),
        }
        for name, arguments in cases.items():
            with self.subTest(name):
                self.refused(site_upload.upload_put, *arguments, connect=never)


class FakeBagiCi:
    """Stands for `bagi-ci drive put`: records each command and answers with the line of a healthy run for the file it is asked about,
    or with `stdout`, `code` and `error` when a test sets them."""

    def __init__(self, drive: str = "1AbC_drive-id") -> None:
        self.drive = drive
        self.commands: list[list[str]] = []
        self.lines: list[dict] = []
        self.stdout: str | None = None
        self.code = 0
        self.error: OSError | None = None

    def __call__(self, command: list[str], **kwargs) -> subprocess.CompletedProcess:
        self.commands.append(command)
        assert kwargs.get("stdout") == subprocess.PIPE and "stderr" not in kwargs and kwargs.get("check") is False, kwargs
        if self.error is not None:
            raise self.error
        file = Path(command[-1])
        stdout = self.stdout
        if stdout is None:
            line = {"drive": self.drive, "size": file.stat().st_size, "sha256": site_upload.file_sha256(file),
                    "path": f"bagi-ci/pages/{command[-2]}/x"}
            self.lines.append(line)
            stdout = f"progress noise\n{json.dumps(line)}\n\n"
        return subprocess.CompletedProcess(command, self.code, stdout=stdout)


class DriveUploadTest(SiteUploadTestCase):
    def setUp(self) -> None:
        super().setUp()
        self.slept: list[float] = []
        self.bagi_ci = FakeBagiCi()
        self.which_names: list[str] = []

    def which(self, name: str) -> str | None:
        self.which_names.append(name)
        return "/opt/tools/bagi-ci"

    def upload(self, server: RecordingServer, tar_path: Path, sha: str, **kwargs):
        kwargs.setdefault("sleep", self.slept.append)
        kwargs.setdefault("which", self.which)
        kwargs.setdefault("runner", self.bagi_ci)
        return site_upload.upload(SITE, PAGE, tar_path, sha, TOKEN, connect=self.connector(server, kwargs.pop("hosts", None)), **kwargs)

    def package(self) -> tuple[Path, str]:
        return self.tar_of(self.make_package(), size_hint=site_upload.PIECE_BYTES + 3)

    def test_the_file_goes_to_the_drive_and_its_id_is_posted_as_json(self) -> None:
        server = self.start_server()
        server.answers(200, {"page": PAGE, "game": "BagiFake"})
        tar_path, sha = self.package()
        hosts: list[str] = []
        self.assertEqual(self.upload(server, tar_path, sha, hosts=hosts), {"page": PAGE, "game": "BagiFake"})
        self.assertEqual(self.bagi_ci.commands, [["/opt/tools/bagi-ci", "drive", "put", PAGE, str(tar_path)]])
        self.assertEqual(hosts, [SITE])
        (request,) = server.requests
        self.assertEqual((request["method"], request["path"]), ("POST", f"/api/v1/builds/{PAGE}/drive"))
        headers = request["headers"]
        self.assertEqual(headers["authorization"], f"Bearer {TOKEN}")
        self.assertEqual(headers["content-type"], "application/json")
        self.assertEqual(headers["content-length"], str(len(request["body"])))
        self.assertNotIn("x-expected-access", headers)
        self.assertEqual(json.loads(request["body"]), {"drive": "1AbC_drive-id", "sha256": sha, "size": tar_path.stat().st_size})
        self.assertEqual(self.which_names, ["bagi-ci"])

    def test_an_apk_and_an_app_zip_go_to_the_app_route_and_name_the_access(self) -> None:
        for kind, name in ((site_upload.APP, "Game.apk"), (site_upload.MACOS_APP, "Game-macos.zip")):
            with self.subTest(name):
                server = self.start_server()
                server.answers(200, {"page": PAGE})
                package = self.temp / name
                package.write_bytes(b"PK\x03\x04" + os.urandom(500))
                self.upload(server, package, site_upload.file_sha256(package), kind=kind, access="approved")
                (request,) = server.requests
                self.assertEqual((request["method"], request["path"]), ("POST", f"/api/v1/apps/{PAGE}/drive"))
                self.assertEqual(request["headers"]["content-type"], "application/json", "the Drive route has no body type of its kind")
                self.assertEqual(request["headers"]["x-expected-access"], "approved")
                self.assertEqual(json.loads(request["body"])["size"], package.stat().st_size)

    def test_an_owner_page_is_named_in_the_header(self) -> None:
        server = self.start_server()
        server.answers(200, {"page": PAGE})
        tar_path, sha = self.package()
        self.upload(server, tar_path, sha, access="owner")
        self.assertEqual(server.requests[0]["headers"]["x-expected-access"], "owner")

    def test_a_put_that_fails_or_lies_is_an_error_and_no_connection_is_made(self) -> None:
        tar_path, sha = self.package()
        size = tar_path.stat().st_size
        good = {"drive": "abc", "size": size, "sha256": sha, "path": "x"}
        cases = {
            "exit code": {"code": 1, "stdout": json.dumps(good)},
            "no line": {"stdout": "\n  \n"},
            "bad json": {"stdout": "not json"},
            "not an object": {"stdout": "[1]"},
            "no drive": {"stdout": json.dumps({key: value for key, value in good.items() if key != "drive"})},
            "no sha256": {"stdout": json.dumps({key: value for key, value in good.items() if key != "sha256"})},
            "other size": {"stdout": json.dumps({**good, "size": size + 1})},
            "size as text": {"stdout": json.dumps({**good, "size": str(size)})},
            "size as bool": {"stdout": json.dumps({**good, "size": True})},
            "other sha256": {"stdout": json.dumps({**good, "sha256": hashlib.sha256(b"y").hexdigest()})},
            "drive with a space": {"stdout": json.dumps({**good, "drive": "a b"})},
            "empty drive": {"stdout": json.dumps({**good, "drive": ""})},
            "drive as number": {"stdout": json.dumps({**good, "drive": 7})},
            "drive too long": {"stdout": json.dumps({**good, "drive": "d" * (site_upload.MAX_DRIVE_ID_CHARS + 1)})},
            "drive with a control character": {"stdout": json.dumps({**good, "drive": "a\x01b"})},
        }
        for name, settings in cases.items():
            with self.subTest(name):
                self.bagi_ci = FakeBagiCi()
                self.bagi_ci.stdout = settings.get("stdout")
                self.bagi_ci.code = settings.get("code", 0)

                def never(host, timeout):
                    raise AssertionError("connected")

                self.refused(site_upload.upload, SITE, PAGE, tar_path, sha, TOKEN, connect=never, which=self.which, runner=self.bagi_ci)

    def test_what_bagi_ci_prints_is_never_quoted(self) -> None:
        tar_path, sha = self.package()
        self.bagi_ci.stdout = f"{TOKEN} secret line"
        self.bagi_ci.code = 3
        error = self.refused(site_upload.upload, SITE, PAGE, tar_path, sha, TOKEN, which=self.which, runner=self.bagi_ci)
        self.assertIn("exit code 3", str(error))
        self.assertNotIn("secret line", str(error))
        self.bagi_ci.code = 0
        error = self.refused(site_upload.upload, SITE, PAGE, tar_path, sha, TOKEN, which=self.which, runner=self.bagi_ci)
        self.assertNotIn("secret line", str(error))

    def test_a_bagi_ci_that_cannot_start_is_an_error(self) -> None:
        tar_path, sha = self.package()
        self.bagi_ci.error = PermissionError(13, "Permission denied")
        error = self.refused(site_upload.upload, SITE, PAGE, tar_path, sha, TOKEN, which=self.which, runner=self.bagi_ci)
        self.assertIn("PermissionError", str(error))

    def test_output_that_is_not_utf_8_is_a_line_that_is_no_json(self) -> None:
        tar_path, sha = self.package()
        script = "import sys; sys.stdout.buffer.write(bytes([0xff, 0xfe, 0x0a]))"

        def runner(command, **kwargs):
            return subprocess.run([sys.executable, "-c", script], **{"encoding": "utf-8", **kwargs})

        error = self.refused(site_upload.upload, SITE, PAGE, tar_path, sha, TOKEN, which=self.which, runner=runner)
        self.assertIn("not a JSON object", str(error))

    def test_a_refused_certificate_and_an_unknown_host_end_at_once(self) -> None:
        tar_path, sha = self.package()
        failures = {
            "certificate": ssl.SSLCertVerificationError(1, "certificate verify failed"),
            "unknown host": socket.gaierror(socket.EAI_NONAME, "name not known"),
        }
        for name, failure in failures.items():
            with self.subTest(name):
                self.slept.clear()
                tries: list[str] = []
                error = self.refused(site_upload.upload, SITE, PAGE, tar_path, sha, TOKEN, connect=self.failing(failure, tries),
                                     sleep=self.slept.append, which=self.which, runner=FakeBagiCi())
                self.assertIn(type(failure).__name__, str(error))
                self.assertEqual((len(tries), self.slept), (1, []))

    def test_a_name_that_could_not_be_looked_up_just_now_is_tried_again(self) -> None:
        tar_path, sha = self.package()
        tries: list[str] = []
        failure = socket.gaierror(socket.EAI_AGAIN, "temporary failure in name resolution")
        self.refused(site_upload.upload, SITE, PAGE, tar_path, sha, TOKEN, connect=self.failing(failure, tries),
                     sleep=self.slept.append, which=self.which, runner=self.bagi_ci)
        self.assertEqual(len(tries), len(site_upload.RETRY_WAIT_SECONDS) + 1)

    def test_a_connect_that_times_out_is_a_failed_connect_and_is_tried_again(self) -> None:
        tar_path, sha = self.package()
        failures = {"the socket's timeout": TimeoutError("timed out"),
                    "the system's": OSError(errno.ETIMEDOUT, "the connection attempt timed out")}
        routes = {"upload": (site_upload.upload, {"which": self.which, "runner": self.bagi_ci}),
                  "upload_put": (site_upload.upload_put, {})}
        for name, failure in failures.items():
            for route, (call, extra) in routes.items():
                with self.subTest(failure=name, route=route):
                    self.slept.clear()
                    tries: list[str] = []
                    error = self.refused(call, SITE, PAGE, tar_path, sha, TOKEN, connect=self.failing(failure, tries),
                                         sleep=self.slept.append, **extra)
                    self.assertIn(f"cannot connect to {SITE}: TimeoutError", str(error))
                    self.assertEqual(len(tries), len(site_upload.RETRY_WAIT_SECONDS) + 1)
                    self.assertEqual(self.slept, list(site_upload.RETRY_WAIT_SECONDS))

    def test_a_connection_the_system_gave_up_is_posted_again(self) -> None:
        tar_path, sha = self.package()
        for step in ("send", "getresponse"):
            with self.subTest(step):
                self.slept.clear()
                server = self.start_server()
                server.answers(200, {"page": PAGE})
                failures = [OSError(errno.ETIMEDOUT, "the connection timed out")]
                connect = self.given_up_once(server, step, failures)
                self.assertEqual(site_upload.upload(SITE, PAGE, tar_path, sha, TOKEN, connect=connect, sleep=self.slept.append,
                                                    which=self.which, runner=self.bagi_ci), {"page": PAGE})
                self.assertEqual(failures, [])
                self.assertEqual(self.slept, [site_upload.RETRY_WAIT_SECONDS[0]])

    @staticmethod
    def given_up_once(server: RecordingServer, step: str, failures: list[OSError]):
        """A `connect` to `server` whose method `step` raises the failure of `failures` the first time it is called."""

        class GivenUp(http.client.HTTPConnection):
            pass

        def fail_first(self, *args):
            if failures:
                if self.sock is None:
                    self.connect()
                # nothing more comes on a connection the system gave up, so the read for an early answer must not wait for one
                with contextlib.suppress(OSError):  # the server may have answered and closed it already
                    self.sock.shutdown(socket.SHUT_RDWR)
                raise failures.pop()
            return getattr(http.client.HTTPConnection, step)(self, *args)

        setattr(GivenUp, step, fail_first)
        return lambda host, timeout: GivenUp("127.0.0.1", server.port, timeout=timeout)

    def failing(self, failure: OSError, tries: list[str]):
        """A `connect` whose connections fail with `failure` when they are made; `tries` gets the host of each."""

        class Failing(http.client.HTTPConnection):
            def connect(self) -> None:
                tries.append(self.host)
                raise failure

        return lambda host, timeout: Failing(host, timeout=timeout)

    def test_a_missing_bagi_ci_is_refused_before_it_is_run(self) -> None:
        tar_path, sha = self.package()
        error = self.refused(site_upload.upload, SITE, PAGE, tar_path, sha, TOKEN, which=lambda name: None, runner=self.bagi_ci)
        self.assertIn("bagi-ci", str(error))
        self.assertIn("bagi-ci drive login", str(error))
        self.assertEqual(self.bagi_ci.commands, [])
        self.assertEqual(site_upload.find_bagi_ci(self.which), "/opt/tools/bagi-ci")
        self.refused(site_upload.find_bagi_ci, lambda name: None)

    def test_a_site_being_deployed_is_posted_to_again_and_the_drive_step_is_not_repeated(self) -> None:
        tar_path, sha = self.package()
        for status in (502, 503, 504):
            with self.subTest(status=status):
                self.slept.clear()
                self.bagi_ci = FakeBagiCi()
                server = self.start_server()
                server.script = [("read", status)]
                server.answers(200, {"page": PAGE})
                hosts: list[str] = []
                self.assertEqual(self.upload(server, tar_path, sha, hosts=hosts), {"page": PAGE})
                self.assertEqual(len(server.requests), 2)
                self.assertEqual(hosts, [SITE, SITE], "each try is a new connection")
                self.assertEqual(server.requests[0]["body"], server.requests[1]["body"])
                self.assertEqual(len(self.bagi_ci.commands), 1)
                self.assertEqual(self.slept, [site_upload.RETRY_WAIT_SECONDS[0]])

    def test_a_connection_that_broke_is_posted_again(self) -> None:
        tar_path, sha = self.package()
        server = self.start_server()
        server.script = [("drop", 200), ("drop", 200)]
        server.answers(200, {"page": PAGE})
        self.assertEqual(self.upload(server, tar_path, sha), {"page": PAGE})
        self.assertEqual(len(server.requests), 3)
        self.assertEqual(len(self.bagi_ci.commands), 1)
        self.assertEqual(self.slept, list(site_upload.RETRY_WAIT_SECONDS[:2]))

    def test_a_site_that_stays_down_gives_the_last_error_after_the_tries(self) -> None:
        tar_path, sha = self.package()
        server = self.start_server()
        server.answers(503, {"detail": f"the Drive refused {TOKEN}"})
        error = self.refused(self.upload, server, tar_path, sha)
        tries = len(site_upload.RETRY_WAIT_SECONDS) + 1
        self.assertEqual(len(server.requests), tries)
        self.assertEqual(len(self.bagi_ci.commands), 1)
        self.assertIn("(503): the Drive refused", str(error))
        self.assertIn(f"after {tries} tries", str(error))

    def test_a_refusal_is_not_tried_again_and_its_detail_is_in_the_error(self) -> None:
        tar_path, sha = self.package()
        for status in (400, 401, 404, 409, 422, 500):
            with self.subTest(status=status):
                server = self.start_server()
                server.answers(status, {"detail": f"detail of {status} {TOKEN}"})
                error = self.refused(self.upload, server, tar_path, sha)
                self.assertEqual(len(server.requests), 1)
                self.assertIn(f"({status}): detail of {status}", str(error))
                self.assertNotIn(TOKEN, str(error))
        self.assertEqual(self.slept, [])

    def test_a_200_that_is_no_json_object_is_an_error(self) -> None:
        tar_path, sha = self.package()
        server = self.start_server()
        server.answers(200, raw=b"[1]")
        self.refused(self.upload, server, tar_path, sha)

    def test_a_site_that_never_answers_ends_at_the_timeout(self) -> None:
        tar_path, sha = self.package()
        server = self.start_server()
        server.mode = "hang"
        self.refused(self.upload, server, tar_path, sha, timeout=ANSWER_TIMEOUT_SECONDS)
        self.assertTrue(server.recorded.wait(10), "the request never reached the server")
        self.assertEqual(len(server.requests), 1)
        self.assertEqual(self.slept, [])

    def test_bad_arguments_are_refused_before_the_drive_step(self) -> None:
        tar_path, sha = self.package()
        cases = {
            "page": (SITE, "Demo/../x", tar_path, sha, TOKEN),
            "sha": (SITE, PAGE, tar_path, "ABC", TOKEN),
            "token": (SITE, PAGE, tar_path, sha, f"{MARKER}\r\nX-Evil: 1"),
            "file": (SITE, PAGE, self.temp / "missing.tar", sha, TOKEN),
        }
        for name, arguments in cases.items():
            with self.subTest(name):
                self.refused(site_upload.upload, *arguments, which=self.which, runner=self.bagi_ci)
        self.refused(site_upload.upload, SITE, PAGE, tar_path, sha, TOKEN, access="everyone", which=self.which, runner=self.bagi_ci)
        self.assertEqual(self.bagi_ci.commands, [])


class ReadTokenTest(SiteUploadTestCase):
    def write_env(self, text: str | bytes, folder: Path | None = None) -> Path:
        folder = folder or self.temp
        path = folder / ".env"
        path.write_bytes(text if isinstance(text, bytes) else text.encode("utf-8"))
        return folder

    def test_the_environment_is_read_first(self) -> None:
        folder = self.write_env(f"{site_upload.ENV_VARIABLE}=from-file\n")
        self.assertEqual(site_upload.read_token(folder, {site_upload.ENV_VARIABLE: "from-environment"}), "from-environment")

    def test_an_empty_environment_value_falls_back_to_the_file(self) -> None:
        folder = self.write_env(f"{site_upload.ENV_VARIABLE}=from-file\n")
        self.assertEqual(site_upload.read_token(folder, {site_upload.ENV_VARIABLE: ""}), "from-file")

    def test_the_file_is_read_with_comments_export_quotes_and_a_bom(self) -> None:
        cases = {
            "plain": "ENGINE_SITE_UPLOAD_TOKEN=abc123\n",
            "comments": "# a comment\n\nOTHER=1\n  # indented comment\nENGINE_SITE_UPLOAD_TOKEN=abc123\n",
            "export": "export ENGINE_SITE_UPLOAD_TOKEN=abc123\n",
            "double quotes": 'ENGINE_SITE_UPLOAD_TOKEN="abc123"\n',
            "single quotes": "ENGINE_SITE_UPLOAD_TOKEN='abc123'\n",
            "inline comment": "ENGINE_SITE_UPLOAD_TOKEN=abc123 # issued today\n",
            "comment after quotes": 'ENGINE_SITE_UPLOAD_TOKEN="abc123"  # issued today\n',
            "spaces around": "  ENGINE_SITE_UPLOAD_TOKEN = abc123  \n",
            "crlf": "OTHER=1\r\nENGINE_SITE_UPLOAD_TOKEN=abc123\r\n",
            "other names are no match": "ENGINE_SITE_UPLOAD_TOKEN_OLD=nope\nXENGINE_SITE_UPLOAD_TOKEN=nope\nENGINE_SITE_UPLOAD_TOKEN=abc123\n",
            "no final newline": "ENGINE_SITE_UPLOAD_TOKEN=abc123",
        }
        for name, text in cases.items():
            with self.subTest(name):
                self.assertEqual(site_upload.read_token(self.write_env(text), {}), "abc123")
        with self.subTest("bom"):
            self.assertEqual(site_upload.read_token(self.write_env(b"\xef\xbb\xbfENGINE_SITE_UPLOAD_TOKEN=abc123\n"), {}), "abc123")

    def test_the_last_value_wins_when_the_name_repeats(self) -> None:
        folder = self.write_env("ENGINE_SITE_UPLOAD_TOKEN=first\nENGINE_SITE_UPLOAD_TOKEN=second\n")
        self.assertEqual(site_upload.read_token(folder, {}), "second")

    def test_a_missing_file_a_missing_name_and_an_empty_value_name_the_variable_and_the_file(self) -> None:
        def folder_with(name: str, text: str | None) -> Path:
            folder = self.temp / name
            folder.mkdir()
            return self.write_env(text, folder) if text is not None else folder

        cases = {
            "no file": folder_with("nowhere", None),
            "no name": folder_with("a", "OTHER=1\n"),
            "empty": folder_with("b", "ENGINE_SITE_UPLOAD_TOKEN=\n"),
            "empty quotes": folder_with("c", 'ENGINE_SITE_UPLOAD_TOKEN=""\n'),
        }
        for name, folder in cases.items():
            with self.subTest(name):
                error = self.refused(site_upload.read_token, folder, {})
                self.assertIn(site_upload.ENV_VARIABLE, str(error))
                self.assertIn(str(folder / ".env"), str(error))

    def test_an_unusable_value_is_refused_without_quoting_it(self) -> None:
        values = {
            "space": f"{MARKER} with space",
            "tab": f"{MARKER}\tx",
            "control": f"{MARKER}\x01x",
            "non ascii": f"{MARKER}é",
            "too long": MARKER + "a" * 600,
        }
        for name, value in values.items():
            with self.subTest(name, source="environment"):
                error = self.refused(site_upload.read_token, self.temp, {site_upload.ENV_VARIABLE: value})
                self.assertIn(site_upload.ENV_VARIABLE, str(error))
                self.assertIn("environment", str(error))
        for name, value in values.items():
            if "\t" in value or "\x01" in value:
                continue
            with self.subTest(name, source="file"):
                folder = self.temp / f"f-{name.replace(' ', '-')}"
                folder.mkdir()
                self.write_env(f"{site_upload.ENV_VARIABLE}={value}\n", folder)
                error = self.refused(site_upload.read_token, folder, {})
                self.assertIn(site_upload.ENV_VARIABLE, str(error))
                self.assertIn(str(folder / ".env"), str(error))

    def test_a_quote_that_does_not_close_is_refused_without_quoting_it(self) -> None:
        for text in (f'ENGINE_SITE_UPLOAD_TOKEN="{MARKER}\n', f'ENGINE_SITE_UPLOAD_TOKEN="{MARKER}" trailing\n'):
            with self.subTest(text):
                error = self.refused(site_upload.read_token, self.write_env(text), {})
                self.assertIn("line 1", str(error))

    def test_a_file_that_is_not_utf8_is_refused(self) -> None:
        error = self.refused(site_upload.read_token, self.write_env(b"ENGINE_SITE_UPLOAD_TOKEN=\xff\xfe\n"), {})
        self.assertIn(site_upload.ENV_VARIABLE, str(error))

    def test_the_process_environment_is_the_default_source(self) -> None:
        from unittest import mock
        with mock.patch.dict(os.environ, {site_upload.ENV_VARIABLE: "from-process"}):
            self.assertEqual(site_upload.read_token(self.temp / "no-such-folder"), "from-process")


if __name__ == "__main__":
    unittest.main()


class MainCheckoutTest(unittest.TestCase):
    def test_a_worktree_reads_the_env_of_its_main_checkout_and_a_plain_folder_its_own(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            main = Path(temp) / "main"
            main.mkdir()
            empty = Path(temp) / "empty.gitconfig"
            empty.write_text("", encoding="utf-8")
            # the user's git config, with its signing and hooks, stays out of the temporary repository
            config = unittest.mock.patch.dict(os.environ, {"GIT_CONFIG_GLOBAL": str(empty), "GIT_CONFIG_SYSTEM": str(empty)})
            config.start()
            self.addCleanup(config.stop)
            run = lambda *args: subprocess.run(["git", "-C", str(main), *args], capture_output=True, check=True)  # noqa: E731
            run("init", "-q")
            run("-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "--allow-empty", "-m", "first")
            worktree = Path(temp) / "worktree"
            run("worktree", "add", "-q", "--detach", str(worktree))
            self.assertEqual(site_upload.main_checkout(worktree).resolve(), main.resolve())
            self.assertEqual(site_upload.main_checkout(main).resolve(), main.resolve())
            plain = Path(temp) / "plain"
            plain.mkdir()
            self.assertEqual(site_upload.main_checkout(plain), plain)
