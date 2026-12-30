"""artgen_server_http.py, artgen_server_tokens.py and artgen_server.py: the order API over real sockets, who it answers and what it
refuses."""

import hashlib
import http.client
import json
import os
import queue
import re
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import artgen_ci  # noqa: E402
import artgen_gpu_lock  # noqa: E402
import artgen_server  # noqa: E402
import artgen_server_http as server_http  # noqa: E402
import artgen_server_orders as orders  # noqa: E402
import artgen_server_tokens as server_tokens  # noqa: E402
import ci_generate  # noqa: E402
from artgen_generators import GeneratorState  # noqa: E402
from test_artgen_server_orders import lay_out, submission  # noqa: E402

DEADLINE_SECONDS = 60
MACHINE = {"state": "online", "note": ""}


class Service:
    """The service's listener over a store with no queue behind it."""

    def __init__(self, data, store, origins=()):
        self.data = data
        self.store = store
        self.tokens = server_tokens.TokenStore(data / artgen_server.TOKENS_FILE)
        self.server = server_http.Server(0, server_http.Api(store, self.tokens, lambda: MACHINE, origins))
        self.port = self.server.server_address[1]
        self.thread = threading.Thread(target=self.server.serve_forever, kwargs={"poll_interval": 0.02}, daemon=True)
        self.thread.start()

    def close(self):
        self.server.shutdown()
        self.server.server_close()

    def token(self, name="mac", kind=server_tokens.ORDER):
        return self.tokens.issue(name, kind)[0]

    def call(self, token, method, path, body=None, headers=None):
        """(status, headers, the parsed JSON or the bytes) of a request below the API's base."""
        return call(self.port, token, method, path, body, headers)

    def done_order(self, token="mac", key="k1", content=b"picture"):
        order_id = self.store.submit(token, submission(key=key))
        self.store.take_next()
        folder = self.store.folder_of(order_id)
        lay_out(folder / "run-1", "out/rook_1.png", content, record={"seed": 7, "preset": "sprite"})
        self.store.finish(order_id, orders.DONE, files=orders.files_of(folder / "run-1", folder))
        return order_id


def call(port, token, method, path, body=None, headers=None):
    connection = http.client.HTTPConnection("127.0.0.1", port, timeout=DEADLINE_SECONDS)
    try:
        sent = {"Authorization": f"Bearer {token}"} if token else {}
        data = json.dumps(body).encode("utf-8") if isinstance(body, dict) else body
        connection.request(method, server_http.BASE + path, body=data, headers={**sent, **(headers or {})})
        answer = connection.getresponse()
        payload = answer.read()
        if answer.headers.get("Content-Type") == "application/json":
            payload = json.loads(payload)
        return answer.status, answer.headers, payload
    finally:
        connection.close()


def raw(port, head, body=b""):
    """The status line and the rest of the answer to bytes no HTTP client would send."""
    with socket.create_connection(("127.0.0.1", port), timeout=DEADLINE_SECONDS) as connection:
        connection.sendall("\r\n".join([*head, "", ""]).encode("ascii") + body)
        answer = b""
        while data := connection.recv(65536):
            answer += data
    line, _, rest = answer.partition(b"\r\n")
    return line.decode("ascii"), rest


@pytest.fixture
def service(tmp_path):
    made = Service(tmp_path / "data", orders.OrderStore(tmp_path / "data"))
    yield made
    made.close()


def test_an_order_is_posted_listed_looked_at_and_canceled(service):
    token = service.token()
    status, _, answer = service.call(token, "GET", "/status")
    assert status == 200 and answer == {"machine": MACHINE, "presets": artgen_ci.engine_presets()}
    status, headers, answer = service.call(token, "POST", "/orders", submission())
    order_id = answer["id"]
    assert status == 200 and headers["Connection"] == "close" and headers["Server"] == "bagi-art"
    [row] = service.call(token, "GET", "/orders")[2]["orders"]
    assert (row["id"], row["key"], row["app"], row["state"], row["preset"], row["subject"]) \
        == (order_id, "k1", "chess", "queued", "sprite", "a red gem")
    status, _, view = service.call(token, "GET", f"/orders/{order_id}")
    assert status == 200 and (view["id"], view["state"], view["ahead"], view["files"]) == (order_id, "queued", 0, [])
    assert service.call(token, "POST", f"/orders/{order_id}/cancel", {})[::2] == (200, {})
    assert service.call(token, "GET", f"/orders/{order_id}")[2]["state"] == "canceled"


def test_a_file_of_a_done_order_is_served_as_its_bytes(service):
    token = service.token()
    content = bytes(range(256)) * 1024
    order_id = service.done_order(content=content)
    [row] = service.call(token, "GET", f"/orders/{order_id}")[2]["files"]
    assert (row["n"], row["artifact"], row["name"], row["provenance"]) == (0, "art", "rook_1.png", {"seed": 7, "preset": "sprite"})
    status, headers, data = service.call(token, "GET", f"/orders/{order_id}/files/0")
    assert status == 200 and headers["Content-Type"] == "application/octet-stream"
    assert (len(data), hashlib.sha256(data).hexdigest()) == (row["size"], row["sha256"])
    assert service.call(token, "GET", f"/orders/{order_id}/files/1")[0] == 404
    (service.store.folder_of(order_id) / "run-1" / "out" / "rook_1.png").unlink()
    status, _, refusal = service.call(token, "GET", f"/orders/{order_id}/files/0")
    assert status == 410 and refusal["detail"]


def test_the_same_key_answers_the_same_order(service):
    token = service.token()
    first = service.call(token, "POST", "/orders", submission())[2]
    assert service.call(token, "POST", "/orders", submission(count=3))[2] == first
    assert len(service.store.rows()) == 1


def test_a_refused_order_and_a_full_queue_say_why(service):
    token = service.token()
    status, _, refusal = service.call(token, "POST", "/orders", submission(order="no order"))
    assert status == 422 and "order" in refusal["detail"]
    for body in (b"{", b"[" * 100000, b'"text"'):
        assert service.call(token, "POST", "/orders", body)[0] == 422
    for number in range(orders.MAX_OPEN_ORDERS):
        assert service.call(token, "POST", "/orders", submission(key=f"k{number}"))[0] == 200
    assert service.call(token, "POST", "/orders", submission(key="one-more"))[0] == 429


@pytest.mark.parametrize("method, path", [
    ("GET", "/status"), ("GET", "/orders"), ("POST", "/orders"), ("GET", "/orders/{id}"), ("GET", "/orders/{id}/files/0"),
    ("POST", "/orders/{id}/cancel"), ("POST", "/orders/{id}/choice"), ("GET", "/nothing"),
])
def test_without_a_live_token_every_request_is_401(service, method, path):
    token, record = service.tokens.issue("mac")
    order_id = service.done_order()
    path = path.format(id=order_id)
    body = submission(key="k2") if method == "POST" else None
    for wrong in (None, "bagi_art_wrong"):
        status, headers, answer = service.call(wrong, method, path, body)
        assert (status, headers["WWW-Authenticate"]) == (401, "Bearer") and set(answer) == {"detail"}
    assert service.tokens.revoke(record.id)
    assert service.call(token, method, path, body)[0] == 401
    assert len(service.store.rows()) == 1


def test_the_token_is_checked_before_the_body_is_read(service):
    head = [f"POST {server_http.BASE}/orders HTTP/1.1", "Host: x", "Authorization: Bearer no", "Content-Length: 1000000",
            "Expect: 100-continue"]
    # No body is ever sent, and no "100 Continue" invites one
    assert raw(service.port, head)[0] == "HTTP/1.1 401 Unauthorized"


@pytest.mark.parametrize("lines, body", [
    (["Content-Length: 3000000"], b""),
    (["Transfer-Encoding: chunked"], b"2\r\n{}\r\n0\r\n\r\n"),
    ([], b""),
    (["Content-Length: 2", "Content-Length: 2"], b"{}"),
    (["Content-Length: -1"], b""),
])
def test_a_body_without_one_bounded_length_is_refused(service, lines, body):
    head = [f"POST {server_http.BASE}/orders HTTP/1.1", "Host: x", f"Authorization: Bearer {service.token()}", *lines]
    line, rest = raw(service.port, head, body)
    assert line == "HTTP/1.1 422 Unprocessable Entity" and b'"detail"' in rest


def test_an_admitted_body_is_asked_for_with_100_continue(service):
    body = json.dumps(submission()).encode("utf-8")
    head = [f"POST {server_http.BASE}/orders HTTP/1.1", "Host: x", f"Authorization: Bearer {service.token()}",
            f"Content-Length: {len(body)}", "Expect: 100-continue"]
    line, rest = raw(service.port, head, body)
    assert line == "HTTP/1.1 100 Continue" and b"200 OK" in rest


def test_another_names_order_is_as_unknown_as_none(service):
    order_id = service.done_order()
    other = service.token("phone")
    unknown = service.call(other, "GET", "/orders/0000")[::2]
    assert unknown[0] == 404
    for method, path in (("GET", ""), ("GET", "/files/0"), ("POST", "/cancel")):
        assert service.call(other, method, f"/orders/{order_id}{path}", {} if method == "POST" else None)[::2] == unknown
    assert service.call(other, "GET", "/orders")[2] == {"orders": []}
    # The name keeps its orders under a new token
    assert service.call(service.token("mac"), "GET", f"/orders/{order_id}")[0] == 200


def test_a_choosing_token_sees_every_order_and_orders_nothing(service):
    mine = service.done_order()
    queued = service.store.submit("laptop", submission(key="k2"))
    phone = service.token("phone", server_tokens.CHOOSE)
    assert service.call(phone, "GET", "/status")[0] == 200
    assert [row["id"] for row in service.call(phone, "GET", "/orders")[2]["orders"]] == [queued, mine]
    assert service.call(phone, "GET", f"/orders/{queued}")[0] == 200
    assert service.call(phone, "GET", f"/orders/{mine}/files/0")[2] == b"picture"
    assert service.call(phone, "POST", f"/orders/{mine}/choice", {"files": {"0": "chosen"}})[::2] == (200, {})
    assert service.call(phone, "POST", "/orders", submission(key="k3"))[0] == 403
    assert service.call(phone, "POST", f"/orders/{queued}/cancel", {})[0] == 403
    assert [row["state"] for row in service.store.rows()] == [orders.QUEUED, orders.DONE]
    # The choice of an order token stays within its name
    other = service.token("laptop")
    assert service.call(other, "POST", f"/orders/{mine}/choice", {"files": {"0": "rejected"}})[0] == 404
    assert service.store.view(mine)["files"][0]["choice"] == "chosen"


def test_a_choice_is_set_cleared_and_read_after_a_restart(service):
    token = service.token()
    order_id = service.done_order()
    folder = service.store.folder_of(order_id)
    lay_out(folder / "run-1", "out/rook_2.png", b"another")
    service.store.finish(order_id, orders.DONE, files=orders.files_of(folder / "run-1", folder))

    def choose(files, of=order_id):
        return service.call(token, "POST", f"/orders/{of}/choice", {"files": files})[0]

    def choices(view):
        return [row.get("choice") for row in view["files"]]

    assert choose({"0": "chosen", "1": "rejected"}) == 200
    assert choose({"1": "chosen"}) == 200
    reloaded = orders.OrderStore(service.data)
    assert choices(reloaded.view(order_id)) == ["chosen", "chosen"]
    assert choose({"0": "none"}) == 200
    view = service.call(token, "GET", f"/orders/{order_id}")[2]
    assert "choice" not in view["files"][0] and choices(view) == [None, "chosen"]

    assert choose({"0": "chosen", "9": "chosen"}) == 404
    assert choose({"0": "chosen"}, of="0000") == 404
    for body in ({}, {"files": []}, {"files": {"0": "maybe"}}, {"files": {"00": "chosen"}}, {"files": {"0": "chosen", "x": "none"}}):
        assert service.call(token, "POST", f"/orders/{order_id}/choice", body)[0] == 422
    assert choices(service.store.view(order_id)) == [None, "chosen"]
    queued = service.store.submit("mac", submission(key="k2"))
    assert choose({"0": "chosen"}, of=queued) == 409


def test_a_listed_pages_browser_is_answered_and_others_get_no_header(tmp_path):
    page, stranger = "https://phone.example", "https://elsewhere.example"
    service = Service(tmp_path, orders.OrderStore(tmp_path), [page])
    try:
        preflight = {"Origin": page, "Access-Control-Request-Method": "POST", "Access-Control-Request-Headers": "authorization"}
        status, headers, _ = service.call(None, "OPTIONS", "/orders", headers=preflight)
        assert status == 204 and headers["Access-Control-Allow-Origin"] == page
        assert "Authorization" in headers["Access-Control-Allow-Headers"] and "POST" in headers["Access-Control-Allow-Methods"]
        status, headers, _ = service.call(None, "OPTIONS", "/orders", headers={**preflight, "Origin": stranger})
        assert status == 401 and "Access-Control-Allow-Origin" not in headers
        token = service.token()
        for origin, allowed in ((page, page), (stranger, None)):
            status, headers, _ = service.call(token, "GET", "/orders", headers={"Origin": origin})
            assert (status, headers["Access-Control-Allow-Origin"]) == (200, allowed)
        # A refusal too, so that the page can say why
        assert service.call("wrong", "GET", "/orders", headers={"Origin": page})[1]["Access-Control-Allow-Origin"] == page
    finally:
        service.close()


@pytest.mark.parametrize("text", ["*", "null", "phone.example", "https://phone.example/page", "ftp://phone.example"])
def test_what_is_no_origin_of_a_page_is_refused_on_the_command_line(text, capsys):
    with pytest.raises(SystemExit):
        artgen_server.main(["serve", "--origin", text])
    assert "no origin" in capsys.readouterr().err


def test_only_the_requests_of_the_api_are_answered(service):
    token = service.token()
    order_id = service.done_order()
    for method, path in (("GET", "/orders/../tokens.json"), ("GET", f"/orders/{order_id}/files/../record.json"),
                         ("GET", f"/orders/{order_id}/cancel"), ("GET", "/status/")):
        assert service.call(token, method, path)[0] == 404
    assert raw(service.port, ["GET /tokens.json HTTP/1.1", "Host: x", f"Authorization: Bearer {token}"])[0] == "HTTP/1.1 404 Not Found"
    line, rest = raw(service.port, [f"DELETE {server_http.BASE}/orders/secret-text HTTP/1.1", "Host: x"])
    assert line.startswith("HTTP/1.1 501") and b"secret-text" not in rest


def test_nothing_of_a_request_is_logged(service, capsys, monkeypatch):
    token = service.token()
    words = "words of the order's text"
    service.call(token, "POST", "/orders", submission())
    service.call(token, "POST", "/orders", words.encode())
    service.call(f"{token}x", "GET", "/orders")

    def broken(*_args):
        raise RuntimeError(f"{words} {token}")

    monkeypatch.setattr(service.store, "rows", broken)
    assert service.call(token, "GET", "/orders")[0] == 500
    printed = "".join(capsys.readouterr())
    assert "RuntimeError" in printed
    assert token not in printed and words not in printed and "Bearer" not in printed


def test_the_token_file_holds_hashes_and_denies_all_once_it_cannot_be_read(service):
    token = service.token()
    path = service.tokens.path
    assert token not in path.read_text(encoding="utf-8") and hashlib.sha256(token.encode()).hexdigest() in path.read_text(encoding="utf-8")
    if os.name != "nt":
        assert path.stat().st_mode & 0o777 == 0o600
    assert service.call(token, "GET", "/status")[0] == 200
    path.write_text("{", encoding="utf-8")
    assert service.call(token, "GET", "/status")[0] == 401
    with pytest.raises(server_tokens.TokenError):
        service.tokens.issue("mac")
    assert path.read_text(encoding="utf-8") == "{"


def test_the_tokens_are_issued_listed_and_revoked_on_the_command_line(tmp_path, capsys):
    data = ["--data", str(tmp_path)]
    assert artgen_server.main(["token", "issue", "--name", "mac", *data]) == 0
    token = capsys.readouterr().out.split()[-1]
    store = server_tokens.TokenStore(tmp_path / artgen_server.TOKENS_FILE)
    record = store.verify(token)
    assert (record.name, record.kind) == ("mac", "order")
    assert artgen_server.main(["token", "list", *data]) == 0
    listed = capsys.readouterr().out
    assert record.id in listed and token not in listed and record.sha256 not in listed
    assert artgen_server.main(["token", "revoke", record.id, *data]) == 0
    assert artgen_server.main(["token", "revoke", record.id, *data]) == 1
    assert store.verify(token) is None
    assert artgen_server.main(["token", "issue", "--name", "a b", *data]) == 1


@pytest.mark.skipif(os.name == "nt", reason="Windows has no POSIX mode of a folder")
def test_the_token_command_makes_a_data_folder_only_its_owner_opens(tmp_path, capsys):
    data = tmp_path / "data"
    assert artgen_server.main(["token", "issue", "--name", "mac", "--data", str(data)]) == 0
    assert data.stat().st_mode & 0o777 == 0o700


def test_the_machine_says_what_keeps_a_run_from_starting(monkeypatch):
    assert server_http.machine_state("fake", None) == MACHINE
    lock = artgen_gpu_lock.FileLock(artgen_gpu_lock.gpu_lock_path())
    assert lock.try_acquire()
    try:
        assert server_http.machine_state("fake", None)["state"] == "busy"
    finally:
        lock.release()

    def probe(state, url="http://127.0.0.1:8188"):
        monkeypatch.setattr(ci_generate, "comfyui_status", lambda args: ci_generate.ComfyUIProbe(state, "why", url, None))
        return server_http.machine_state("comfyui", None)

    assert probe(GeneratorState.NOT_INSTALLED)["state"] == "offline" and probe(GeneratorState.NOT_INSTALLED)["note"]
    # A run starts a local ComfyUI itself, and no other
    assert probe(GeneratorState.NOT_RUNNING) == MACHINE and probe(GeneratorState.READY) == MACHINE
    assert probe(GeneratorState.NOT_RUNNING, "http://10.0.0.2:8188")["state"] == "offline"


def serving(data):
    """The process of `serve` with the fake generator over `data`, and the lines it prints."""
    command = [sys.executable, str(ARTGEN_DIR / "artgen_server.py"), "serve", "--port", "0", "--generator", "fake", "--data", str(data)]
    process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env={**os.environ, "PYTHONUTF8": "1"})
    lines = queue.Queue()
    threading.Thread(target=lambda: [lines.put(line) for line in process.stdout], daemon=True).start()
    return process, lines


def test_serve_runs_an_order_to_its_files_alone_in_its_data_folder(tmp_path):
    token = server_tokens.TokenStore(tmp_path / artgen_server.TOKENS_FILE).issue("mac")[0]
    tmp_path.chmod(0o755)
    process, lines = serving(tmp_path)
    second = None
    try:
        port = int(re.search(r"http://127\.0\.0\.1:(\d+)/api/art/v1", lines.get(timeout=DEADLINE_SECONDS))[1])
        if os.name != "nt":
            assert tmp_path.stat().st_mode & 0o777 == 0o700
        second, said = serving(tmp_path)
        assert second.wait(DEADLINE_SECONDS) == 1 and "another service" in said.get(timeout=DEADLINE_SECONDS)
        order_id = call(port, token, "POST", "/orders", submission(count=1))[2]["id"]
        deadline = time.monotonic() + DEADLINE_SECONDS
        while (view := call(port, token, "GET", f"/orders/{order_id}")[2])["state"] in orders.OPEN_STATES:
            assert time.monotonic() < deadline, "the order never ended"
            time.sleep(0.05)
        assert view["state"] == "done", view
        [row] = view["files"]
        data = call(port, token, "GET", f"/orders/{order_id}/files/{row['n']}")[2]
        assert hashlib.sha256(data).hexdigest() == row["sha256"]
    finally:
        for started in (process, second):
            if started:
                started.terminate()
                started.wait(DEADLINE_SECONDS)
