"""Tests of tools/web/serve.py: a real server on port 0 of 127.0.0.1 in a thread, asked with http.client.
Run: python -m unittest discover tools/web/tests"""

import ast
import base64
import contextlib
import gzip
import http.client
import io
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import unittest
import unittest.mock
from pathlib import Path

from web_fixtures import CONTENT, GAME, HANG_SECONDS, FakeBrotli, Watchdog, write_build_output

import package
import serve


class Response:
    def __init__(self, response: http.client.HTTPResponse):
        self.status = response.status
        self.headers = {name.lower(): value for name, value in response.getheaders()}
        self.body = response.read()


class ServerTestCase(unittest.TestCase):
    """The server over a dist folder made by package.py (with the fake brotli: its .br body is the marker plus the content)."""

    brotli = FakeBrotli
    cross_origin_isolation = False
    basic_auth = None

    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        root = Path(self._temp.name)
        self.dist = root / "dist"
        package.package(write_build_output(root / "build"), self.dist, brotli_module=self.brotli)
        (root / "secret.txt").write_text("outside the served folder", encoding="utf-8")
        options = dict(quiet=True, basic_auth=self.basic_auth)
        options.update(self.server_options(root))
        self.server = serve.make_server(self.dist, "127.0.0.1", 0, self.cross_origin_isolation, **options)
        self.port = self.server.server_address[1]
        # server_close() then joins the request threads, so none of them is still at work in the temp folder when it is removed. It
        # waits for ever for a client that keeps its connection, so every case closes its own.
        self.server.daemon_threads = False
        thread = threading.Thread(target=self.server.serve_forever, kwargs={"poll_interval": 0.01}, daemon=True)
        thread.start()
        self.addCleanup(self.stop_server, thread)

    def server_options(self, root: Path) -> dict:
        """More keyword arguments of make_server() (the match store of test_match_upload.py); `root` is the temp folder of the test."""
        return {}

    def stop_server(self, thread):
        self.server.shutdown()
        self.server.server_close()
        thread.join(timeout=HANG_SECONDS)

    def request(self, path: str, method: str = "GET", headers: dict | None = None, body: bytes | None = None) -> Response:
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=HANG_SECONDS)
        try:
            connection.request(method, path, body=body, headers=headers or {})
            return Response(connection.getresponse())
        finally:
            connection.close()


class ContentTypeTest(ServerTestCase):
    def test_each_file_has_its_content_type(self):
        for path, expected in (("/", "text/html; charset=utf-8"), ("/index.html", "text/html; charset=utf-8"),
                               (f"/{GAME}.js", "text/javascript"), (f"/{GAME}.wasm", "application/wasm"),
                               (f"/{GAME}.data", "application/octet-stream"), ("/manifest.json", "application/json")):
            with self.subTest(path):
                response = self.request(path)
                self.assertEqual(response.status, 200)
                self.assertEqual(response.headers["content-type"], expected)

    def test_the_content_type_is_that_of_the_file_also_when_it_is_sent_compressed(self):
        response = self.request(f"/{GAME}.wasm", headers={"Accept-Encoding": "gzip"})
        self.assertEqual(response.headers["content-type"], "application/wasm")

    def test_the_web_app_manifest_and_the_icons_have_their_types(self):
        for path, expected in (("/manifest.webmanifest", "application/manifest+json"), ("/icons/icon-192.png", "image/png"),
                               ("/icons/apple-touch-icon.png", "image/png")):
            with self.subTest(path):
                response = self.request(path)
                self.assertEqual(response.status, 200)
                self.assertEqual(response.headers["content-type"], expected)
        self.assertEqual(json.loads(self.request("/manifest.webmanifest").body)["display"], "fullscreen")
        self.assertEqual(self.request("/icons/icon-192.png").body[:8], b"\x89PNG\r\n\x1a\n")

    def test_a_file_of_an_unknown_type_is_octet_stream(self):
        (self.dist / "thing.xyz").write_bytes(b"1")
        self.assertEqual(self.request("/thing.xyz").headers["content-type"], "application/octet-stream")


class EncodingTest(ServerTestCase):
    def test_without_accept_encoding_the_plain_file_is_sent(self):
        response = self.request(f"/{GAME}.wasm")
        self.assertEqual(response.body, CONTENT[f"{GAME}.wasm"])
        self.assertNotIn("content-encoding", response.headers)
        self.assertEqual(response.headers["vary"], "Accept-Encoding")
        self.assertEqual(int(response.headers["content-length"]), len(response.body))

    def test_brotli_is_preferred_over_gzip(self):
        response = self.request(f"/{GAME}.wasm", headers={"Accept-Encoding": "gzip, deflate, br"})
        self.assertEqual(response.headers["content-encoding"], "br")
        self.assertEqual(response.body, FakeBrotli.MARKER + CONTENT[f"{GAME}.wasm"])
        self.assertEqual(response.headers["vary"], "Accept-Encoding")
        self.assertEqual(int(response.headers["content-length"]), len(response.body))

    def test_gzip_when_only_gzip_is_accepted(self):
        response = self.request(f"/{GAME}.js", headers={"Accept-Encoding": "gzip"})
        self.assertEqual(response.headers["content-encoding"], "gzip")
        self.assertEqual(gzip.decompress(response.body), CONTENT[f"{GAME}.js"])
        self.assertEqual(int(response.headers["content-length"]), len(response.body))

    def test_an_encoding_with_q_0_is_not_used(self):
        response = self.request(f"/{GAME}.js", headers={"Accept-Encoding": "br;q=0, gzip;q=0.5"})
        self.assertEqual(response.headers["content-encoding"], "gzip")
        response = self.request(f"/{GAME}.js", headers={"Accept-Encoding": "br;q=0, gzip;q=0"})
        self.assertNotIn("content-encoding", response.headers)

    def test_a_star_accepts_the_best_variant(self):
        self.assertEqual(self.request(f"/{GAME}.js", headers={"Accept-Encoding": "*"}).headers["content-encoding"], "br")

    def test_an_encoding_the_client_does_not_know_gets_the_plain_file(self):
        response = self.request(f"/{GAME}.js", headers={"Accept-Encoding": "deflate, zstd"})
        self.assertNotIn("content-encoding", response.headers)
        self.assertEqual(response.body, CONTENT[f"{GAME}.js"])

    def test_a_file_without_variants_has_no_vary_and_no_encoding(self):
        (self.dist / "plain.txt").write_bytes(b"plain")
        response = self.request("/plain.txt", headers={"Accept-Encoding": "br, gzip"})
        self.assertNotIn("content-encoding", response.headers)
        self.assertNotIn("vary", response.headers)

    def test_the_variants_are_not_files_of_their_own(self):
        for path in (f"/{GAME}.wasm.gz", f"/{GAME}.wasm.br"):
            with self.subTest(path):
                self.assertEqual(self.request(path).status, 404)

    def test_the_head_of_a_compressed_answer_has_the_headers_and_no_body(self):
        get = self.request(f"/{GAME}.wasm", headers={"Accept-Encoding": "br"})
        head = self.request(f"/{GAME}.wasm", method="HEAD", headers={"Accept-Encoding": "br"})
        self.assertEqual(head.body, b"")
        for name in ("content-length", "content-encoding", "content-type", "etag", "vary", "cache-control"):
            self.assertEqual(head.headers[name], get.headers[name], name)


class WithoutBrotliTest(ServerTestCase):
    brotli = None

    def test_br_is_not_offered_when_the_package_has_no_br_copy(self):
        response = self.request(f"/{GAME}.js", headers={"Accept-Encoding": "br, gzip"})
        self.assertEqual(response.headers["content-encoding"], "gzip")


class CachingTest(ServerTestCase):
    def test_every_file_is_no_cache_and_never_immutable(self):
        # the names are not hashed, so a cached .js / .wasm / .data would outlive a deploy; no-cache + ETag costs a 304 per file
        (self.dist / "sub").mkdir()
        (self.dist / "sub" / "index.html").write_bytes(b"x")
        paths = ("/", "/index.html", "/manifest.json", "/manifest.webmanifest", "/icons/icon-512.png", "/sub/index.html",
                 f"/{GAME}.js", f"/{GAME}.wasm", f"/{GAME}.data")
        for path in paths:
            with self.subTest(path):
                self.assertEqual(self.request(path).headers["cache-control"], "no-cache")

    def test_the_web_app_manifest_has_an_etag_and_answers_304(self):
        first = self.request("/manifest.webmanifest")
        second = self.request("/manifest.webmanifest", headers={"If-None-Match": first.headers["etag"]})
        self.assertEqual((second.status, second.body), (304, b""))
        self.assertEqual(second.headers["cache-control"], "no-cache")

    def test_a_game_file_that_a_deploy_replaced_is_sent_again(self):
        for name in (f"{GAME}.js", f"{GAME}.wasm", f"{GAME}.data"):
            with self.subTest(name):
                before = self.request(f"/{name}").headers["etag"]
                (self.dist / name).write_bytes(b"a new build of the engine")
                after = self.request(f"/{name}", headers={"If-None-Match": before})
                self.assertEqual((after.status, after.body), (200, b"a new build of the engine"))
                self.assertNotEqual(after.headers["etag"], before)

    def test_an_unchanged_file_answers_304_without_a_body(self):
        for path in ("/index.html", f"/{GAME}.wasm"):
            with self.subTest(path):
                first = self.request(path)
                etag = first.headers["etag"]
                second = self.request(path, headers={"If-None-Match": etag})
                self.assertEqual(second.status, 304)
                self.assertEqual(second.body, b"")
                self.assertEqual(second.headers["etag"], etag)
                self.assertEqual(second.headers["cache-control"], first.headers["cache-control"])

    def test_if_none_match_takes_a_list_a_weak_tag_and_a_star(self):
        etag = self.request(f"/{GAME}.js").headers["etag"]
        for header in (f'"nope", {etag}', f"W/{etag}", "*"):
            with self.subTest(header):
                self.assertEqual(self.request(f"/{GAME}.js", headers={"If-None-Match": header}).status, 304)
        self.assertEqual(self.request(f"/{GAME}.js", headers={"If-None-Match": '"nope"'}).status, 200)

    def test_each_encoding_has_its_own_tag(self):
        tags = {self.request(f"/{GAME}.js", headers={"Accept-Encoding": coding}).headers["etag"] for coding in ("identity", "gzip", "br")}
        self.assertEqual(len(tags), 3)
        plain = self.request(f"/{GAME}.js").headers["etag"]
        self.assertEqual(self.request(f"/{GAME}.js", headers={"If-None-Match": plain, "Accept-Encoding": "gzip"}).status, 200)

    def test_a_changed_file_has_a_new_tag(self):
        before = self.request("/manifest.json").headers["etag"]
        (self.dist / "manifest.json").write_text("{}  \n", encoding="utf-8")
        self.assertNotEqual(self.request("/manifest.json").headers["etag"], before)
        self.assertEqual(self.request("/manifest.json", headers={"If-None-Match": before}).status, 200)


class RoutingTest(ServerTestCase):
    def test_healthz_is_200_ok(self):
        response = self.request("/healthz")
        self.assertEqual((response.status, response.body), (200, b"ok"))
        self.assertEqual(self.request("/healthz", method="HEAD").status, 200)

    def test_a_query_string_is_ignored(self):
        self.assertEqual(self.request(f"/{GAME}.js?v=3").status, 200)
        self.assertEqual(self.request("/healthz?probe=1").status, 200)

    def test_a_missing_file_is_404(self):
        self.assertEqual(self.request("/nothing.js").status, 404)
        self.assertEqual(self.request("/nothing.js", method="HEAD").status, 404)

    def test_a_folder_is_404_except_the_root(self):
        (self.dist / "sub").mkdir()
        self.assertEqual(self.request("/sub").status, 404)
        self.assertEqual(self.request("/sub/").status, 404)
        self.assertEqual(self.request("/").status, 200)

    def test_a_path_that_leaves_the_folder_is_404(self):
        for path in ("/../secret.txt", "/%2e%2e/secret.txt", "/..%2fsecret.txt", "/a/../../secret.txt", "/%2E%2E%2Fsecret.txt",
                     "/..\\secret.txt", "/..%5csecret.txt", "/sub/../../secret.txt", "//../secret.txt"):
            with self.subTest(path):
                response = self.request(path)
                self.assertEqual(response.status, 404)
                self.assertNotIn(b"outside the served folder", response.body)

    def test_a_nul_byte_in_the_path_is_404(self):
        self.assertEqual(self.request("/index.html%00.js").status, 404)

    def test_a_link_that_points_out_of_the_folder_is_404(self):
        link = self.dist / "link.txt"
        try:
            link.symlink_to(self.dist.parent / "secret.txt")
        except (OSError, NotImplementedError):
            self.skipTest("no symbolic links here")
        self.assertEqual(self.request("/link.txt").status, 404)

    def test_other_methods_are_405(self):
        for method in ("POST", "PUT", "DELETE", "PATCH", "OPTIONS", "TRACE", "FOO"):
            with self.subTest(method):
                response = self.request("/index.html", method=method)
                self.assertEqual(response.status, 405)
                self.assertEqual(response.headers["allow"], "GET, HEAD")

    def test_the_server_header_does_not_name_the_python_version(self):
        server = self.request("/healthz").headers["server"]
        self.assertIn("BagiWebServe", server)
        self.assertNotIn("Python", server)
        self.assertEqual(server, "BagiWebServe")

    def test_a_405_closes_the_connection_so_an_unread_body_is_not_a_request(self):
        body = b"GET /healthz HTTP/1.1\r\n\r\n"
        head = b"POST /index.html HTTP/1.1\r\nHost: x\r\nContent-Length: " + str(len(body)).encode() + b"\r\n\r\n"
        with socket.create_connection(("127.0.0.1", self.port), timeout=HANG_SECONDS) as connection:
            connection.sendall(head + body)
            received = b""
            while True:  # to the end of the stream: a timeout here means the server kept the connection open
                chunk = connection.recv(65536)
                if not chunk:
                    break
                received += chunk
        self.assertTrue(received.startswith(b"HTTP/1.1 405"), received)
        self.assertEqual(received.count(b"HTTP/1."), 1, received)  # the body was not taken for a second request

    def test_several_requests_on_one_connection_work(self):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=HANG_SECONDS)
        try:
            for path in (f"/{GAME}.wasm", "/nothing", "/healthz", f"/{GAME}.js"):
                connection.request("GET", path)
                response = connection.getresponse()
                response.read()
            self.assertEqual(response.status, 200)
        finally:
            connection.close()


class ServedFileTest(ServerTestCase):
    """The file behind an answer. Windows cannot remove or replace an open one, and whoever holds a whole answer may do either at once
    (`test_web_smoke.py` removes a folder of a running server)."""

    def before_each_write(self, call):
        """Has `call(data)` run before every write of the server to a connection it takes from now on."""
        handler = self.server.RequestHandlerClass
        setup = handler.setup

        def watched_setup(this):
            setup(this)
            write = this.wfile.write

            def watched(data):
                call(data)
                return write(data)

            this.wfile.write = watched

        patch = unittest.mock.patch.object(handler, "setup", watched_setup)
        patch.start()
        self.addCleanup(patch.stop)

    def test_no_file_is_open_at_the_write_that_completes_the_answer(self):
        large = os.urandom(2 * serve.COPY_CHUNK + 5)
        (self.dist / "large.bin").write_bytes(large)
        (self.dist / "empty.bin").write_bytes(b"")
        etag = self.request("/large.bin").headers["etag"]
        opened, open_at_write = [], []
        self.before_each_write(lambda data: open_at_write.append(any(not stream.closed for stream in opened)))
        open_path = Path.open

        def collected(path, *args, **kwargs):
            opened.append(open_path(path, *args, **kwargs))
            return opened[-1]

        cases = (("a body in several pieces", "GET", "/large.bin", {}, 200, large),
                 ("HEAD", "HEAD", "/large.bin", {}, 200, b""),
                 ("304", "GET", "/large.bin", {"If-None-Match": etag}, 304, b""),
                 ("an empty file", "GET", "/empty.bin", {}, 200, b""))
        with unittest.mock.patch.object(Path, "open", collected):
            for name, method, path, headers, status, body in cases:
                with self.subTest(name):
                    opened.clear()
                    open_at_write.clear()
                    response = self.request(path, method=method, headers=headers)
                    self.assertEqual((response.status, len(response.body)), (status, len(body)))
                    self.assertTrue(response.body == body, "the body is not the file")
                    self.assertTrue(opened, "no file was opened through Path.open, so nothing was watched")
                    self.assertFalse(open_at_write[-1])

    def test_a_file_that_changed_size_after_the_headers_gives_no_more_than_they_said(self):
        path = self.dist / "changing.bin"
        replacement = []

        def replace_after_the_headers(data):
            if data.startswith(b"HTTP/"):
                path.write_bytes(replacement[0])

        self.before_each_write(replace_after_the_headers)
        # a file that grew is cut at the length of the headers; one that shrank ends the connection, which a client would else wait on
        for name, after, header, body in (("grew", b"0123456789", "Connection: close\r\n", b"01234"), ("shrank", b"01", "", b"01")):
            with self.subTest(name):
                path.write_bytes(b"01234")
                replacement[:] = [after]
                with socket.create_connection(("127.0.0.1", self.port), timeout=HANG_SECONDS) as connection:
                    connection.sendall(f"GET /changing.bin HTTP/1.1\r\nHost: x\r\n{header}\r\n".encode())
                    received = b""
                    while chunk := connection.recv(65536):
                        received += chunk
                head, _, sent = received.partition(b"\r\n\r\n")
                self.assertIn(b"Content-Length: 5\r\n", head)
                self.assertEqual(sent, body)


class CrossOriginIsolationTest(ServerTestCase):
    def test_off_by_default(self):
        for path in ("/", "/healthz", "/nothing"):
            with self.subTest(path):
                headers = self.request(path).headers
                self.assertNotIn("cross-origin-opener-policy", headers)
                self.assertNotIn("cross-origin-embedder-policy", headers)


class CrossOriginIsolationOnTest(ServerTestCase):
    cross_origin_isolation = True

    def test_every_answer_carries_the_two_headers(self):
        for path, method in (("/", "GET"), (f"/{GAME}.wasm", "GET"), ("/index.html", "HEAD"), ("/healthz", "GET"), ("/nothing", "GET"),
                             ("/index.html", "POST")):
            with self.subTest(path=path, method=method):
                headers = self.request(path, method=method).headers
                self.assertEqual(headers["cross-origin-opener-policy"], "same-origin")
                self.assertEqual(headers["cross-origin-embedder-policy"], "require-corp")

    def test_a_304_carries_them_too(self):
        etag = self.request("/index.html").headers["etag"]
        response = self.request("/index.html", headers={"If-None-Match": etag})
        self.assertEqual(response.status, 304)
        self.assertEqual(response.headers["cross-origin-embedder-policy"], "require-corp")


def basic(user: str, password: str) -> dict:
    return {"Authorization": "Basic " + base64.b64encode(f"{user}:{password}".encode("utf-8")).decode("ascii")}


class BasicAuthTest(ServerTestCase):
    cross_origin_isolation = True
    basic_auth = ("tester", "s3cret: pa\u00dfword")

    def test_a_request_without_credentials_is_401_with_a_challenge(self):
        for path, method in (("/", "GET"), (f"/{GAME}.wasm", "GET"), ("/index.html", "HEAD"), ("/nothing", "GET"), ("/manifest.json", "GET")):
            with self.subTest(path=path, method=method):
                response = self.request(path, method=method)
                self.assertEqual(response.status, 401)
                self.assertTrue(response.headers["www-authenticate"].startswith("Basic realm="))
                self.assertEqual(response.body, b"" if method == "HEAD" else b"authorization required")

    def test_wrong_credentials_are_401(self):
        for headers in (basic("tester", "wrong"), basic("other", self.basic_auth[1]), basic("tester", ""),
                        {"Authorization": "Basic not base64!"}, {"Authorization": "Bearer abc"}, {"Authorization": "Basic"}):
            with self.subTest(headers=headers):
                self.assertEqual(self.request("/", headers=headers).status, 401)

    def test_the_right_credentials_get_the_file_and_every_other_answer(self):
        headers = basic(*self.basic_auth)
        self.assertEqual(self.request("/", headers=headers).status, 200)
        self.assertEqual(self.request(f"/{GAME}.wasm", headers=headers).status, 200)
        self.assertEqual(self.request("/nothing", headers=headers).status, 404)
        etag = self.request("/index.html", headers=headers).headers["etag"]
        self.assertEqual(self.request("/index.html", headers={**headers, "If-None-Match": etag}).status, 304)

    def test_the_web_app_manifest_and_the_icons_are_served_to_the_credentials_and_refused_without(self):
        # the page links the manifest with crossorigin="use-credentials": the browser then sends the Basic header with that request
        headers = basic(*self.basic_auth)
        for path, content_type in (("/manifest.webmanifest", "application/manifest+json"), ("/icons/apple-touch-icon.png", "image/png")):
            with self.subTest(path):
                response = self.request(path, headers=headers)
                self.assertEqual((response.status, response.headers["content-type"]), (200, content_type))
                self.assertEqual(self.request(path).status, 401)
        self.assertEqual(self.request("/manifest.webmanifest", headers=headers).headers["cache-control"], "no-cache")

    def test_the_scheme_is_case_insensitive(self):
        headers = {"Authorization": basic(*self.basic_auth)["Authorization"].replace("Basic", "basic")}
        self.assertEqual(self.request("/", headers=headers).status, 200)

    def test_healthz_stays_open_for_the_health_check(self):
        response = self.request("/healthz")
        self.assertEqual(response.status, 200)
        self.assertEqual(response.body, b"ok")

    def test_the_401_carries_the_isolation_headers_too(self):
        headers = self.request("/").headers
        self.assertEqual(headers["cross-origin-opener-policy"], "same-origin")
        self.assertEqual(headers["cross-origin-embedder-policy"], "require-corp")

    def test_other_methods_need_the_credentials_too_and_a_401_closes_the_connection(self):
        response = self.request("/index.html", method="POST")
        self.assertEqual(response.status, 401)
        self.assertEqual(response.headers["connection"], "close")
        self.assertEqual(self.request("/index.html", method="POST", headers=basic(*self.basic_auth)).status, 405)


class BasicAuthOffTest(ServerTestCase):
    def test_an_open_server_never_asks(self):
        self.assertEqual(self.request("/").status, 200)
        self.assertNotIn("www-authenticate", self.request("/").headers)
        self.assertEqual(self.request("/", headers=basic("any", "thing")).status, 200)


class IsolationDecisionTest(unittest.TestCase):
    """Who decides on the two headers: a switch, then COOP_COEP, then manifest.json's `threads`, then on."""

    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        self.root = Path(self._temp.name)

    def write_manifest(self, text: str):
        (self.root / "manifest.json").write_text(text, encoding="utf-8")

    def decide(self, argv=(), environ=None):
        args = serve.parse_args(list(argv), environ=environ or {})
        return serve.decide_cross_origin_isolation(args.cross_origin_isolation, args.isolation_source, self.root)

    def test_without_a_manifest_the_headers_are_on(self):
        on, reason = self.decide()
        self.assertTrue(on)
        self.assertIn("by default", reason)

    def test_the_manifest_decides_when_nothing_was_asked(self):
        self.write_manifest('{"game": "G", "threads": true, "files": {}}')
        on, reason = self.decide()
        self.assertTrue(on)
        self.assertIn("threads: true", reason)
        self.write_manifest('{"game": "G", "threads": false, "files": {}}')
        on, reason = self.decide()
        self.assertFalse(on)
        self.assertIn("threads: false", reason)

    def test_a_manifest_without_a_usable_threads_member_counts_as_no_manifest(self):
        for text in ("{}", '{"threads": "no"}', '{"threads": 0}', "[]", "not json", ""):
            with self.subTest(text=text):
                self.write_manifest(text)
                self.assertTrue(self.decide()[0])

    def test_the_commits_of_package_py_do_not_change_the_decision(self):
        for threads in ("true", "false"):
            self.write_manifest(f'{{"game": "G", "threads": {threads}, "files": {{}}}}')
            without = self.decide()
            self.write_manifest(f'{{"game": "G", "threads": {threads}, "commits": {{"engine": "abc1234", "game": "def5678"}}, "files": {{}}}}')
            self.assertEqual(self.decide(), without)

    def test_the_switches_win_over_the_manifest(self):
        self.write_manifest('{"threads": false}')
        on, reason = self.decide(["--cross-origin-isolation"])
        self.assertTrue(on)
        self.assertIn("--cross-origin-isolation", reason)
        self.write_manifest('{"threads": true}')
        on, reason = self.decide(["--no-cross-origin-isolation"])
        self.assertFalse(on)
        self.assertIn("--no-cross-origin-isolation", reason)

    def test_the_variable_wins_over_the_manifest_and_the_switch_over_the_variable(self):
        self.write_manifest('{"threads": false}')
        on, reason = self.decide(environ={"COOP_COEP": "1"})
        self.assertTrue(on)
        self.assertIn("COOP_COEP=1", reason)
        self.write_manifest('{"threads": true}')
        on, reason = self.decide(environ={"COOP_COEP": "0"})
        self.assertFalse(on)
        self.assertIn("COOP_COEP=0", reason)
        self.assertTrue(self.decide(["--cross-origin-isolation"], environ={"COOP_COEP": "0"})[0])
        self.assertFalse(self.decide(["--no-cross-origin-isolation"], environ={"COOP_COEP": "1"})[0])

    def test_an_empty_or_unknown_variable_asks_nothing(self):
        self.write_manifest('{"threads": false}')
        for value in ("", "maybe", "  "):
            with self.subTest(value=value):
                self.assertFalse(self.decide(environ={"COOP_COEP": value})[0])

    def test_the_two_switches_exclude_each_other(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            serve.parse_args(["--cross-origin-isolation", "--no-cross-origin-isolation"], environ={})


class ServedHeadersFollowTheManifestTest(unittest.TestCase):
    """serve.py as a program, the way the image starts it (the CMD of the Dockerfile, no switch) and a person at the keyboard does."""

    def start(self, cwd: Path, argv: list[str], environment: dict):
        process = subprocess.Popen([sys.executable, str(cwd / "serve.py"), *argv], cwd=cwd, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, env=environment, text=True)
        watchdog = Watchdog(process)

        def stop():
            watchdog.cancel()
            process.kill()
            process.wait(timeout=HANG_SECONDS)
            process.stdout.close()
        self.addCleanup(stop)
        line = process.stdout.readline()
        self.assertFalse(watchdog.fired, watchdog.note)
        match = re.search(r"http://[\d.]+:(\d+) ", line)
        self.assertIsNotNone(match, line)
        return int(match.group(1)), line

    def make_service(self, threads: bool | None) -> Path:
        """What the Dockerfile copies: serve.py and the dist/ that package.py makes (`threads` None: a dist/ without a manifest)."""
        # Windows: the python of a venv is a launcher, and the process it started holds the folder a moment after the kill
        temp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.addCleanup(temp.cleanup)
        service = Path(temp.name)
        shutil.copyfile(Path(serve.__file__), service / "serve.py")
        package.package(write_build_output(service / "build"), service / "dist", brotli_module=None, threads=threads is not False)
        if threads is None:
            (service / "dist" / "manifest.json").unlink()
        return service

    def request(self, port: int, path: str, headers: dict | None = None) -> Response:
        connection = http.client.HTTPConnection("127.0.0.1", port, timeout=HANG_SECONDS)
        try:
            connection.request("GET", path, headers=headers or {})
            return Response(connection.getresponse())
        finally:
            connection.close()

    def environment(self, **extra) -> dict:
        environment = {name: value for name, value in os.environ.items()
                       if name not in ("COOP_COEP", serve.BASIC_AUTH_USER_VARIABLE, serve.BASIC_AUTH_PASSWORD_VARIABLE)}
        environment["PORT"] = "0"
        environment.update(extra)
        return environment

    def docker_arguments(self) -> list[str]:
        """The arguments of the CMD of tools/web/Dockerfile after `python serve.py`."""
        text = (Path(serve.__file__).parent / "Dockerfile").read_text(encoding="utf-8")
        command = json.loads(re.search(r"^CMD (\[.*\])$", text, flags=re.MULTILINE).group(1))
        self.assertEqual(command[:2], ["python", "serve.py"])
        return command[2:]

    def test_the_image_command_sends_both_headers_for_a_threaded_dist_on_every_kind_of_answer(self):
        service = self.make_service(threads=True)
        port, line = self.start(service, self.docker_arguments(), self.environment())
        self.assertIn("cross-origin isolation on", line)
        self.assertIn("threads: true", line)
        etag = self.request(port, "/").headers["etag"]
        for path, headers, status in (("/", None, 200), (f"/{GAME}.wasm", None, 200), ("/nothing.js", None, 404),
                                      ("/", {"If-None-Match": etag}, 304), ("/healthz", None, 200)):
            with self.subTest(path=path, status=status):
                response = self.request(port, path, headers)
                self.assertEqual(response.status, status)
                self.assertEqual(response.headers["cross-origin-opener-policy"], "same-origin")
                self.assertEqual(response.headers["cross-origin-embedder-policy"], "require-corp")

    def test_the_image_command_sends_them_for_a_dist_without_a_manifest_too(self):
        service = self.make_service(threads=None)
        port, line = self.start(service, self.docker_arguments(), self.environment())
        self.assertIn("cross-origin isolation on", line)
        self.assertEqual(self.request(port, "/").headers["cross-origin-embedder-policy"], "require-corp")

    def test_the_image_command_sends_none_for_a_single_thread_dist(self):
        service = self.make_service(threads=False)
        port, line = self.start(service, self.docker_arguments(), self.environment())
        self.assertIn("cross-origin isolation off", line)
        self.assertIn("threads: false", line)
        for path in ("/", f"/{GAME}.wasm", "/nothing.js"):
            with self.subTest(path=path):
                headers = self.request(port, path).headers
                self.assertNotIn("cross-origin-opener-policy", headers)
                self.assertNotIn("cross-origin-embedder-policy", headers)

    def test_a_switch_turns_the_headers_off_for_a_threaded_dist(self):
        service = self.make_service(threads=True)
        port, line = self.start(service, [*self.docker_arguments(), "--no-cross-origin-isolation"], self.environment())
        self.assertIn("cross-origin isolation off", line)
        self.assertNotIn("cross-origin-embedder-policy", self.request(port, "/").headers)

    def test_the_image_command_asks_for_the_password_when_the_variables_are_set_and_never_prints_it(self):
        service = self.make_service(threads=True)
        environment = self.environment(BASIC_AUTH_USER="tester", BASIC_AUTH_PASSWORD="hunter22")
        port, line = self.start(service, self.docker_arguments(), environment)
        self.assertIn("password required", line)
        self.assertNotIn("hunter22", line)
        self.assertEqual(self.request(port, "/").status, 401)
        self.assertEqual(self.request(port, "/", basic("tester", "hunter22")).status, 200)
        self.assertEqual(self.request(port, "/healthz").status, 200)

    def test_without_the_variables_the_start_line_says_open(self):
        port, line = self.start(self.make_service(threads=True), self.docker_arguments(), self.environment())
        self.assertIn("access: open", line)
        self.assertEqual(self.request(port, "/").status, 200)

    def test_the_variable_turns_them_off_too(self):
        service = self.make_service(threads=True)
        port, line = self.start(service, self.docker_arguments(), self.environment(COOP_COEP="0"))
        self.assertIn("COOP_COEP=0", line)
        self.assertNotIn("cross-origin-opener-policy", self.request(port, "/").headers)


class ArgumentsTest(unittest.TestCase):
    def test_the_port_comes_from_the_environment_and_defaults_to_8080(self):
        self.assertEqual(serve.parse_args([], environ={}).port, 8080)
        self.assertEqual(serve.parse_args([], environ={"PORT": ""}).port, 8080)
        self.assertEqual(serve.parse_args([], environ={"PORT": "4321"}).port, 4321)
        self.assertEqual(serve.parse_args(["--port", "99"], environ={"PORT": "4321"}).port, 99)

    def test_cross_origin_isolation_is_asked_by_a_switch_or_by_coop_coep_and_is_none_otherwise(self):
        self.assertIsNone(serve.parse_args([], environ={}).cross_origin_isolation)
        self.assertIs(serve.parse_args(["--cross-origin-isolation"], environ={}).cross_origin_isolation, True)
        self.assertIs(serve.parse_args(["--no-cross-origin-isolation"], environ={}).cross_origin_isolation, False)
        self.assertIs(serve.parse_args([], environ={"COOP_COEP": "1"}).cross_origin_isolation, True)
        self.assertIs(serve.parse_args([], environ={"COOP_COEP": "0"}).cross_origin_isolation, False)
        self.assertIsNone(serve.parse_args([], environ={"COOP_COEP": ""}).cross_origin_isolation)

    def test_the_root_defaults_to_dist_and_the_host_to_all_interfaces(self):
        args = serve.parse_args([], environ={})
        self.assertEqual(args.root, Path("dist"))
        self.assertEqual(args.host, "0.0.0.0")

    def test_basic_auth_comes_from_the_two_variables_or_is_none(self):
        self.assertIsNone(serve.parse_args([], environ={}).basic_auth)
        self.assertIsNone(serve.parse_args([], environ={"BASIC_AUTH_USER": "", "BASIC_AUTH_PASSWORD": ""}).basic_auth)
        self.assertEqual(serve.parse_args([], environ={"BASIC_AUTH_USER": "a", "BASIC_AUTH_PASSWORD": "b:c"}).basic_auth, ("a", "b:c"))

    def test_one_variable_without_the_other_or_a_user_with_a_colon_does_not_start(self):
        for environ in ({"BASIC_AUTH_USER": "a"}, {"BASIC_AUTH_PASSWORD": "b"}, {"BASIC_AUTH_USER": "a:b", "BASIC_AUTH_PASSWORD": "c"}):
            with self.subTest(environ=environ), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                serve.parse_args([], environ=environ)

    def test_accept_encoding_parsing(self):
        self.assertEqual(serve.accepted_encodings(None), set())
        self.assertEqual(serve.accepted_encodings("gzip, br;q=0.8"), {"gzip", "br"})
        self.assertEqual(serve.accepted_encodings("GZIP"), {"gzip"})
        self.assertEqual(serve.accepted_encodings("*, br;q=0"), {"gzip"})
        self.assertEqual(serve.accepted_encodings("gzip;q=junk"), set())


class EditorPageTest(unittest.TestCase):
    """main() with a root that holds an editor page or one without; no server is started."""

    BASIC = {"BASIC_AUTH_USER": "studio", "BASIC_AUTH_PASSWORD": "password"}
    SIGN_IN = {"GOOGLE_CLIENT_ID": "client", "GOOGLE_CLIENT_SECRET": "secret", "PUBLIC_URL": "https://studio.example.com",
               "SESSION_SECRET": "s" * 64}
    ALLOW = {**SIGN_IN, "SIGNIN_ALLOW": "me@example.com"}

    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.addCleanup(self._temp.cleanup)
        self.root = Path(self._temp.name)

    def start(self, host: str, environ: dict, manifest: dict | str | None) -> tuple[int, bool, str]:
        """(exit code, whether a server was made, stderr); a `str` is the manifest's text as it is, None leaves no manifest."""
        if manifest is not None:
            text = manifest if isinstance(manifest, str) else json.dumps(manifest)
            (self.root / "manifest.json").write_text(text, encoding="utf-8")
        server = unittest.mock.MagicMock()
        server.server_address = (host, 1)
        errors = io.StringIO()
        with unittest.mock.patch.dict(os.environ, environ, clear=True), \
                unittest.mock.patch.object(serve, "make_server", return_value=server) as make_server, \
                contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(errors):
            code = serve.main(["--root", str(self.root), "--host", host])
        return code, make_server.called, errors.getvalue()

    def test_an_editor_page_that_others_can_reach_does_not_start_without_access_control(self):
        cases = {
            "open": ("0.0.0.0", {}),
            "sign-in without a list": ("0.0.0.0", self.SIGN_IN),
            "another address": ("192.0.2.1", {}),
            **{f"loopback with {marker}": ("127.0.0.1", {marker: "x"}) for marker in serve.RAILWAY_MARKERS},
        }
        for name, (host, environ) in cases.items():
            with self.subTest(name):
                code, made, errors = self.start(host, environ, {"editor": True})
                self.assertEqual((code, made), (1, False))
                self.assertIn("editor page", errors)

    def test_an_editor_page_starts_behind_a_door_or_for_this_machine_only(self):
        cases = {
            "Basic": ("0.0.0.0", {**self.BASIC, "RAILWAY_SERVICE_ID": "x"}),
            "an allowlist": ("0.0.0.0", {**self.ALLOW, "RAILWAY_SERVICE_ID": "x"}),
            **{host: (host, {}) for host in serve.LOOPBACK_HOSTS},
        }
        for name, (host, environ) in cases.items():
            with self.subTest(name):
                code, made, errors = self.start(host, environ, {"editor": True})
                self.assertEqual((code, made), (0, True), errors)

    def test_a_page_without_the_editor_starts_open_as_before(self):
        for name, manifest in (("a manifest of a page", {"threads": True}), ("no manifest", None)):
            with self.subTest(name):
                (self.root / "manifest.json").unlink(missing_ok=True)
                code, made, errors = self.start("0.0.0.0", {"RAILWAY_SERVICE_ID": "x"}, manifest)
                self.assertEqual((code, made), (0, True), errors)

    def test_a_page_that_nothing_clears_of_the_editor_is_not_served_open(self):
        cases = {
            "a truncated manifest": (None, '{"editor": true, "files": {'),
            "a manifest that is no object": (None, "[]"),
            "the build's marker without a manifest": ("BagiDemo.editor", None),
            "the build's marker beside a manifest that says nothing": ("BagiDemo.editor", "{}"),
        }
        for name, (marker, manifest) in cases.items():
            with self.subTest(name):
                for left in self.root.iterdir():
                    left.unlink()
                if marker:
                    (self.root / marker).write_bytes(b"")
                code, made, errors = self.start("0.0.0.0", {}, manifest)
                self.assertEqual((code, made), (1, False))
                self.assertIn("editor page", errors)


class StandaloneTest(unittest.TestCase):
    """The file is the whole image of the Docker service: it imports nothing of this repository, and runs as a program."""

    def test_serve_py_imports_only_the_standard_library(self):
        tree = ast.parse(Path(serve.__file__).read_text(encoding="utf-8"))
        modules = set()
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                modules.update(alias.name.split(".")[0] for alias in node.names)
            elif isinstance(node, ast.ImportFrom) and node.level == 0:
                modules.add(node.module.split(".")[0])
        self.assertEqual(modules - set(sys.stdlib_module_names), set())

    def test_the_program_listens_on_the_port_of_the_environment_and_answers_healthz(self):
        with tempfile.TemporaryDirectory() as temp:
            dist = Path(temp) / "dist"
            dist.mkdir()
            (dist / "index.html").write_bytes(b"<html></html>")
            environment = dict(os.environ, PORT="0", COOP_COEP="1")
            process = subprocess.Popen([sys.executable, serve.__file__, "--root", str(dist), "--host", "127.0.0.1", "--quiet"],
                                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=environment, text=True)
            watchdog = Watchdog(process)
            try:
                line = process.stdout.readline()
                self.assertFalse(watchdog.fired, watchdog.note)
                self.assertIn("cross-origin isolation on", line)
                port = int(line.split("http://127.0.0.1:")[1].split(" ")[0])
                connection = http.client.HTTPConnection("127.0.0.1", port, timeout=HANG_SECONDS)
                connection.request("GET", "/healthz")
                response = connection.getresponse()
                self.assertEqual((response.status, response.read()), (200, b"ok"))
                self.assertEqual(response.getheader("Cross-Origin-Embedder-Policy"), "require-corp")
                connection.close()
            finally:
                watchdog.cancel()
                process.kill()
                process.wait(timeout=HANG_SECONDS)
                process.stdout.close()


if __name__ == "__main__":
    unittest.main()
