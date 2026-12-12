"""The command line (agentremote.py): the tokens in process, `serve` as the program it is."""

import contextlib
import queue
import subprocess
import sys
import threading
from pathlib import Path

import pytest
from fake_control_server import FakeControlServer

import agentremote
from agentremote_tokens import TokenStore

PROGRAM = Path(agentremote.__file__)
TIMEOUT_S = 60.0


def run(capsys, store: Path, *arguments: str) -> tuple[int, str, str]:
    code = agentremote.main([*arguments, "--store", str(store)])
    captured = capsys.readouterr()
    return code, captured.out, captured.err


@contextlib.contextmanager
def serving(store: Path, *arguments: str):
    """`serve` as a program on a free port: yields (the URL of its MCP path, a list that holds its stdout and stderr once it has stopped)."""
    served = subprocess.Popen(
        [sys.executable, str(PROGRAM), "serve", "--port", "0", "--store", str(store), *arguments], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True
    )
    lines: queue.Queue[str] = queue.Queue()
    threading.Thread(target=lambda: lines.put(served.stdout.readline()), daemon=True).start()
    printed: list[str] = []
    try:
        yield lines.get(timeout=TIMEOUT_S).split()[1], printed
    finally:
        served.terminate()
        printed.extend(served.communicate(timeout=TIMEOUT_S))


def test_a_token_is_printed_once_listed_without_it_and_revoked(capsys, tmp_path):
    path = tmp_path / "tokens.json"

    code, issued, _ = run(capsys, path, "issue", "--user", "Alice A", "--port", "8765")
    token = issued.splitlines()[0].rpartition(" ")[2]
    record = TokenStore(path).verify(token)

    assert code == 0 and record is not None and (record.user, record.host, record.port) == ("Alice A", "127.0.0.1", 8765)
    assert issued.count(token) == 1
    assert "claude mcp add --transport http bagi http://127.0.0.1:8767/mcp" in issued

    code, listed, _ = run(capsys, path, "list")
    assert code == 0 and record.id in listed and "Alice A" in listed and "live" in listed
    assert token not in listed and record.sha256 not in listed

    assert run(capsys, path, "revoke", record.id)[0] == 0
    assert TokenStore(path).verify(token) is None
    assert "revoked" in run(capsys, path, "list")[1]
    code, _, errors = run(capsys, path, "revoke", record.id)
    assert code == 1 and record.id in errors


def test_the_list_names_a_token_of_a_tab_as_such(capsys, tmp_path):
    path = tmp_path / "tokens.json"
    _, record = TokenStore(path).issue("alice")

    code, listed, _ = run(capsys, path, "list")

    assert code == 0 and record.id in listed and "the user's tab" in listed and "None" not in listed


@pytest.mark.parametrize("arguments", [["--port", "0"], ["--port", "70000"], ["--port", "8765", "--host", "10.0.0.1"]])
def test_an_editor_that_is_not_a_loopback_endpoint_gets_no_token(capsys, tmp_path, arguments):
    code, output, errors = run(capsys, tmp_path / "tokens.json", "issue", "--user", "alice", *arguments)

    assert code == 2 and output == "" and errors
    assert not (tmp_path / "tokens.json").exists()


def test_a_store_that_does_not_parse_stops_every_command_with_2(capsys, tmp_path):
    path = tmp_path / "tokens.json"
    path.write_text("{", encoding="utf-8")

    for arguments in (["list"], ["revoke", "abc"], ["issue", "--user", "alice", "--port", "8765"], ["serve", "--port", "0"]):
        assert run(capsys, path, *arguments)[0] == 2, arguments
    assert path.read_text(encoding="utf-8") == "{"


@pytest.mark.parametrize("host", ["0.0.0.0", "localhost", "::", "192.168.1.2"])
def test_serve_refuses_every_address_but_the_loopback_one(capsys, tmp_path, host):
    with pytest.raises(SystemExit) as refused:
        agentremote.main(["serve", "--host", host, "--port", "0", "--store", str(tmp_path / "tokens.json")])

    assert refused.value.code == 2
    assert "127.0.0.1 only" in capsys.readouterr().err


def test_the_tokens_need_no_mcp_and_serve_says_that_it_does(tmp_path):
    code = (
        "import sys; sys.modules['mcp'] = sys.modules['uvicorn'] = None; import agentremote; "
        f"store = ['--store', {str(tmp_path / 'tokens.json')!r}]; "
        "assert agentremote.main(['issue', '--user', 'alice', '--port', '8765', *store]) == 0; "
        "assert agentremote.main(['list', *store]) == 0; "
        "sys.exit(agentremote.main(['serve', '--port', '0', *store]))"
    )
    result = subprocess.run([sys.executable, "-c", code], cwd=PROGRAM.parent, capture_output=True, text=True, check=False, timeout=TIMEOUT_S)

    assert result.returncode == 2 and "mcp" in result.stderr, result.stderr


def test_serve_answers_a_token_logs_the_call_and_neither_the_request_nor_the_token(tmp_path):
    pytest.importorskip("mcp")
    from gateway_client import answered, post

    editor = FakeControlServer(lambda method, params: {"games": []} if method == "list_games" else {"editor": "alice"})
    store = TokenStore(tmp_path / "tokens.json")
    token, record = store.issue("alice", "127.0.0.1", editor.start())
    try:
        with serving(store.path) as (url, printed):
            assert "alice" in answered(post(url, token))
            assert post(url, "bagi_wrong").status_code == 401
    finally:
        editor.stop()

    output, log = printed
    assert url.startswith("http://127.0.0.1:") and url.endswith(agentremote.MCP_PATH)
    assert f"token {record.id} tool scene_tree: ok" in log
    assert token not in output + log and "bagi_wrong" not in log
    assert all(" agentremote INFO " in line for line in log.splitlines()), "no access log and no line of the server's or the SDK's own: " + log


def test_serve_admits_a_public_host_and_no_other(tmp_path):
    pytest.importorskip("mcp")
    from gateway_client import post

    path = tmp_path / "tokens.json"
    token, _ = TokenStore(path).issue("alice")

    with serving(path, "--public-host", "Gateway.example") as (url, _):
        assert post(url, token, host="gateway.example:443").status_code == 200
        assert post(url, token).status_code == 200
        assert post(url, token, host="other.example").status_code == 421
        assert post(url, token, host="gateway.example.other.example").status_code == 421


@pytest.mark.parametrize("name", ["", "https://gateway.example", "gateway.example:443", "gateway.example/", "a b", "::1"])
def test_a_public_host_is_a_name_alone(capsys, tmp_path, name):
    with pytest.raises(SystemExit) as refused:
        agentremote.main(["serve", "--public-host", name, "--port", "0", "--store", str(tmp_path / "tokens.json")])

    assert refused.value.code == 2 and "a name alone" in capsys.readouterr().err


def test_the_printed_path_is_the_one_the_app_serves():
    pytest.importorskip("mcp")
    import agentremote_app

    assert agentremote.MCP_PATH == agentremote_app.MCP_PATH
