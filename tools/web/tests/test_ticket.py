"""Tests of the tickets for online rooms of tools/web/serve.py (.claude/rules/rooms-accounts.md, ../ACCESS.md): the form shared with
the room server, who gets one, the settings. Nothing leaves the machine. Run: python -m unittest discover tools/web/tests"""

import base64
import contextlib
import hashlib
import hmac
import io
import json
import os
import re
import unittest
from pathlib import Path
from unittest import mock

from test_sign_in import CLIENT_ID, NOW, SECRET, SignInTestCase, cookie_of  # first: it puts tools/web on the path
from web_fixtures import GAME

import serve

TICKET_SECRET = b"t" * 40
ACCOUNT_SECRET = b"a" * 40
SECRETS = serve.TicketSecrets(TICKET_SECRET, ACCOUNT_SECRET)

# The ticket of tests/BECore/Rooms/RoomTicketTest.cpp, which the room server verifies: change both together
PINNED_SECRET = b"0123456789abcdef0123456789abcdef"
PINNED_ACCOUNT = "00112233445566778899aabbccddeeff"
PINNED_NONCE = "ffeeddccbbaa99887766554433221100"
PINNED_EXPIRY = 1700000120
PINNED_TICKET = ("bt1.eyJhIjoiMDAxMTIyMzM0NDU1NjY3Nzg4OTlhYWJiY2NkZGVlZmYiLCJuIjoiZmZlZWRkY2NiYmFhOTk4ODc3NjY1NTQ0MzMy"
                 "MjExMDAiLCJ4IjoxNzAwMDAwMTIwfQ.NgzycbPF5xw1ybNp2iChqb4ZkFMuaX3mL2URBQcAwWw")


def decoded(part: str) -> bytes:
    return base64.urlsafe_b64decode(part + "=" * (-len(part) % 4))


class FormTest(unittest.TestCase):
    def test_the_ticket_shared_with_the_room_server(self):
        self.assertEqual(serve.make_room_ticket(PINNED_SECRET, PINNED_ACCOUNT, PINNED_NONCE, PINNED_EXPIRY), PINNED_TICKET)

    def test_the_account_id_of_a_subject_never_changes(self):
        # Computed with openssl. This value must never change: every account would become a new one
        secret = b"fedcba9876543210fedcba9876543210"
        self.assertEqual(serve.account_id(secret, "google", "123"), "fdf31594aa0b0f35b3535655b4287341")
        self.assertNotEqual(serve.account_id(secret, "fake", "123"), serve.account_id(secret, "google", "123"))


class TicketTestCase(SignInTestCase):
    store = False

    def server_options(self, root: Path) -> dict:
        return {**super().server_options(root), "ticket_secrets": SECRETS}

    def ask(self, cookie: str | None = None):
        return self.request(serve.TICKET_PATH, headers={"Cookie": cookie} if cookie else {})

    def claims_of(self, response) -> dict:
        """The claims of the ticket of a 200 answer, its signature checked."""
        self.assertEqual(response.status, 200)
        ticket = json.loads(response.body)["ticket"]
        signed, _, signature = ticket.rpartition(".")
        self.assertEqual(decoded(signature), hmac.new(TICKET_SECRET, signed.encode(), hashlib.sha256).digest())
        prefix, _, claims = signed.partition(".")
        self.assertEqual(prefix, "bt1")
        return json.loads(decoded(claims))


class RouteTest(TicketTestCase):
    def test_a_signed_in_visitor_gets_a_short_lived_ticket_of_the_account(self):
        cookie = self.sign_in_as()
        response = self.request(serve.TICKET_PATH, headers={"Cookie": cookie, "Origin": "https://evil.example"})
        claims = self.claims_of(response)
        answer = json.loads(response.body)
        self.assertEqual(sorted(answer), ["expires", "ticket"])
        self.assertEqual(answer["expires"], int(NOW) + 120)
        self.assertEqual((claims["a"], claims["x"]), (serve.account_id(ACCOUNT_SECRET, "google", "123"), answer["expires"]))
        self.assertRegex(claims["n"], re.compile(r"\A[0-9a-f]{32}\Z"))
        self.assertNotEqual(self.claims_of(self.ask(cookie))["n"], claims["n"])
        self.assertEqual((response.headers["content-type"], response.headers["cache-control"]), ("application/json", "no-store"))
        self.assertFalse([name for name in response.headers if name.startswith("access-control-")])

    def test_the_account_follows_the_subject_across_sign_ins_and_not_the_email(self):
        first = self.claims_of(self.ask(self.sign_in_as("one@example.com")))["a"]
        self.request("/auth/signout")
        self.assertEqual(self.claims_of(self.ask(self.sign_in_as("renamed@example.com")))["a"], first)
        self.google.overrides = {"sub": "456"}
        self.assertNotEqual(self.claims_of(self.ask(self.sign_in_as("one@example.com")))["a"], first)

    def test_no_session_is_401_and_a_guest_403(self):
        self.assertEqual(self.ask().status, 401)
        self.assertEqual(self.ask(self.guest()).status, 403)
        state = cookie_of(self.request("/auth/google/start"), serve.STATE_COOKIE)
        self.assertEqual(self.ask(f"{serve.SESSION_COOKIE}={state}").status, 401)
        cookie = self.sign_in_as()
        self.clock.now += 31 * 24 * 3600
        self.assertEqual(self.ask(cookie).status, 401)

    def test_a_session_without_the_subject_stays_signed_in_and_is_asked_to_sign_in_again(self):
        old = self.sign_in.sign({"p": "google", "e": "tester@example.com", "x": NOW + 99})
        cookie = f"{serve.SESSION_COOKIE}={old}"
        self.assertEqual(self.request("/", headers={"Cookie": cookie}).status, 200)
        response = self.ask(cookie)
        self.assertEqual((response.status, response.body), (401, b"sign in again"))

    def test_an_account_gets_so_many_tickets_an_hour_whatever_its_sessions(self):
        cookie = self.sign_in_as()
        for _ in range(120):
            self.assertEqual(self.ask(cookie).status, 200)
        refused = self.ask(cookie)
        self.assertEqual((refused.status, refused.headers["retry-after"]), (429, "3600"))
        self.assertEqual(self.ask(self.sign_in_as()).status, 429)
        self.google.overrides = {"sub": "456"}
        self.assertEqual(self.ask(self.sign_in_as()).status, 200)
        self.clock.now += 3600
        self.assertEqual(self.ask(cookie).status, 200)

    def test_the_log_holds_no_ticket_account_subject_email_or_secret(self):
        self.server.RequestHandlerClass.quiet = False
        self.google.overrides = {"sub": "subject-9876543210"}
        captured = io.StringIO()
        with contextlib.redirect_stderr(captured), contextlib.redirect_stdout(captured):
            response = self.ask(self.sign_in_as("secret.person@example.com"))
        claims = self.claims_of(response)
        log = captured.getvalue()
        self.assertIn(f"GET {serve.TICKET_PATH} ", log)
        parts = json.loads(response.body)["ticket"].split(".")[1:]
        for secret in (*parts, claims["a"], claims["n"], "subject-9876543210", "secret.person", TICKET_SECRET.decode(),
                       ACCOUNT_SECRET.decode()):
            self.assertNotIn(secret, log)


class TicketsOffTest(SignInTestCase):
    def test_without_the_secrets_the_path_is_like_any_other(self):
        self.assertEqual(self.request(serve.TICKET_PATH).status, 401)
        cookie = self.sign_in_as()
        self.assertEqual(self.request(serve.TICKET_PATH, headers={"Cookie": cookie}).status, 404)
        (self.dist / "ticket").write_bytes(b"a file of the package")
        self.assertEqual(self.request(serve.TICKET_PATH, headers={"Cookie": cookie}).body, b"a file of the package")
        self.assertEqual(self.request(f"/{GAME}.js", headers={"Cookie": cookie}).status, 200)


class SettingsTest(unittest.TestCase):
    SIGN_IN = {"GOOGLE_CLIENT_ID": CLIENT_ID, "GOOGLE_CLIENT_SECRET": "x", "PUBLIC_URL": "https://mahjong.example",
               "SESSION_SECRET": SECRET.decode()}
    TICKETS = {"BAGI_ROOMS_TICKET_SECRET": TICKET_SECRET.decode(), "ACCOUNT_ID_SECRET": ACCOUNT_SECRET.decode()}

    def parse(self, environ: dict):
        return serve.parse_args(["--root", "dist"], environ)

    def test_both_secrets_turn_tickets_on_and_neither_leaves_them_off(self):
        self.assertEqual(self.parse({**self.SIGN_IN, **self.TICKETS}).ticket_secrets, SECRETS)
        self.assertIsNone(self.parse(self.SIGN_IN).ticket_secrets)
        self.assertIsNone(self.parse({}).ticket_secrets)

    def test_the_refusals_name_the_variable_and_print_no_value(self):
        good = {**self.SIGN_IN, **self.TICKETS}
        short = "short-value-of-a-secret"
        cases = [
            ({**self.SIGN_IN, "BAGI_ROOMS_TICKET_SECRET": TICKET_SECRET.decode()}, "set together"),
            ({**self.SIGN_IN, "ACCOUNT_ID_SECRET": ACCOUNT_SECRET.decode()}, "set together"),
            ({**good, "BAGI_ROOMS_TICKET_SECRET": short}, "BAGI_ROOMS_TICKET_SECRET must hold at least 32"),
            ({**good, "ACCOUNT_ID_SECRET": short}, "ACCOUNT_ID_SECRET must hold at least 32"),
            (self.TICKETS, "need the sign-in"),
            ({**good, "ACCOUNT_ID_SECRET": TICKET_SECRET.decode()}, "must differ"),
            ({**good, "BAGI_ROOMS_TICKET_SECRET": SECRET.decode()}, "must differ"),
            ({**good, "ACCOUNT_ID_SECRET": SECRET.decode()}, "must differ"),
        ]
        for environ, words in cases:
            with self.subTest(words=words):
                stderr = io.StringIO()
                with contextlib.redirect_stderr(stderr), self.assertRaises(SystemExit):
                    self.parse(environ)
                self.assertIn(words, stderr.getvalue())
                for value in (TICKET_SECRET.decode(), ACCOUNT_SECRET.decode(), SECRET.decode(), short):
                    self.assertNotIn(value, stderr.getvalue())

    def test_the_start_line_says_whether_tickets_are_on_without_the_secrets(self):
        for tickets, words in ((self.TICKETS, "tickets on"), ({}, "tickets off")):
            with self.subTest(words=words):
                stdout = io.StringIO()
                environ = {**self.SIGN_IN, **tickets, "PORT": "0"}
                stop = mock.patch.object(serve.ThreadingHTTPServer, "serve_forever", side_effect=KeyboardInterrupt)
                with contextlib.redirect_stdout(stdout), stop, mock.patch.dict(os.environ, environ, clear=True):
                    self.assertEqual(serve.main(["--root", str(Path(__file__).parent), "--host", "127.0.0.1"]), 0)
                self.assertIn(words, stdout.getvalue())
                for value in (TICKET_SECRET.decode(), ACCOUNT_SECRET.decode(), SECRET.decode()):
                    self.assertNotIn(value, stdout.getvalue())

    def test_a_server_without_sign_in_takes_no_ticket_secrets(self):
        with self.assertRaises(ValueError):
            serve.make_server(Path(__file__).parent, "127.0.0.1", 0, ticket_secrets=SECRETS)


if __name__ == "__main__":
    unittest.main()
