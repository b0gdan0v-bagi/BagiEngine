"""The Gemini API client over a fake API on this machine (fake_gemini.py): the request's shape, what each refusal says about the
state and the bill, that the key goes nowhere but into its header, and the status with its cache. No test here, or anywhere in
the suite (conftest.py), reaches the real service."""

import base64
import json
import socket
import traceback
import urllib.request

import pytest

import artgen_gemini_api
import artgen_generators
import comfyui_check
from artgen_gemini_api import GeminiClient, GeminiError
from artgen_generators import GeneratorState
from fake_gemini import KEY, MODEL, USAGE, Answer, FakeGemini, interaction, refusal

PICTURE = b"\x89PNG\r\n\x1a\n a picture"


class Clock:
    def __init__(self):
        self.now = 1000.0

    def __call__(self):
        return self.now


@pytest.fixture
def key(monkeypatch):
    monkeypatch.setenv("GEMINI_API_KEY", KEY)
    return KEY


def client_of(server, **keys):
    return GeminiClient(server.url, **keys)


def create(client, prompt="a rook", pictures=()):
    return client.create(prompt, pictures, aspect_ratio="1:1", image_size="1K", thinking="minimal")


def closed_port():
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        return listener.getsockname()[1]


# --- the request


def test_a_create_sends_the_documented_request_and_parses_the_answer(gemini_server, key):
    gemini_server.answers.append(interaction(PICTURE, text="here it is", mime="image/jpeg"))
    answer = create(client_of(gemini_server), "a rook", [("image/webp", b"first"), ("image/png", b"second")])
    [sent] = gemini_server.requests
    assert (sent.method, sent.path) == ("POST", "/v1beta/interactions")
    assert sent.headers["x-goog-api-key"] == KEY and sent.headers["content-type"] == "application/json"
    assert sent.headers["api-revision"] == "2026-05-20"
    assert sent.body == {
        "model": MODEL,
        "input": [
            {"type": "text", "text": "a rook"},
            {"type": "image", "mime_type": "image/webp", "data": base64.b64encode(b"first").decode("ascii")},
            {"type": "image", "mime_type": "image/png", "data": base64.b64encode(b"second").decode("ascii")},
        ],
        "response_format": {"type": "image", "aspect_ratio": "1:1", "image_size": "1K"},
        "generation_config": {"thinking_level": "minimal"},
        "store": False,
    }
    assert (answer.id, answer.model, answer.status, answer.text) == ("interaction-1", MODEL, "completed", "here it is")
    assert [(image.mime_type, image.data) for image in answer.images] == [("image/jpeg", PICTURE)]
    assert answer.usage == USAGE and (answer.error_code, answer.error_message) == ("", "")


def test_only_the_models_output_is_read_and_an_error_is_found_wherever_it_stands(gemini_server, key):
    body = {
        "status": "failed",
        "steps": [
            {"type": "thought", "content": [{"type": "image", "data": base64.b64encode(b"draft").decode("ascii")}]},
            {"type": "model_output", "content": [{"type": "text", "text": "no"}, {"type": "image", "data": "not base64!"}, 7, {"type": "image"}]},
            {"type": "model_output", "error": {"code": "image_safety", "message": "blocked"}},
            "junk",
        ],
        "usage": "junk",
    }
    gemini_server.answers.append(Answer(body=body))
    answer = create(client_of(gemini_server))
    assert (answer.status, answer.text, answer.usage, answer.id) == ("failed", "no", {}, "")
    assert [image.data for image in answer.images] == [b"", b""]
    assert (answer.error_code, answer.error_message) == ("image_safety", "blocked")


@pytest.mark.parametrize("body", [{}, {"steps": 3, "error": "text"}, {"steps": [{"type": "model_output", "content": {}}]}])
def test_an_answer_of_another_shape_is_an_interaction_without_pictures(gemini_server, key, body):
    gemini_server.answers.append(Answer(body=body))
    answer = create(client_of(gemini_server))
    assert answer.images == () and answer.status == "" and answer.error_code == ""


def test_the_probe_is_a_free_get_of_the_model(gemini_server, key):
    client = client_of(gemini_server)
    status = client.status()
    assert (status.state, status.reason, status.details) == (GeneratorState.READY, "", {"model": MODEL})
    [sent] = gemini_server.requests
    assert (sent.method, sent.path) == ("GET", f"/v1beta/models/{MODEL}")
    assert sent.headers["x-goog-api-key"] == KEY and sent.headers["api-revision"] == "2026-05-20"
    assert "content-type" not in sent.headers


# --- the key


def test_without_a_key_nothing_is_asked(gemini_server, monkeypatch):
    monkeypatch.setenv("GOOGLE_API_KEY", "a key meant for something else")
    client = client_of(gemini_server)
    status = client.status()
    assert status.state == GeneratorState.NO_KEY and "GEMINI_API_KEY" in status.reason and "geminiApiKey" in status.reason
    with pytest.raises(GeminiError) as error:
        create(client)
    assert not error.value.billed and error.value.state == GeneratorState.NO_KEY
    assert gemini_server.requests == []


def test_the_key_comes_from_the_environment_and_else_from_the_local_settings(gemini_server, monkeypatch):
    settings = comfyui_check.LOCAL_SETTINGS
    settings.write_text(json.dumps({"geminiApiKey": " of-the-file \n", "comfyuiUrl": "x"}), encoding="utf-8")
    client = client_of(gemini_server)  # the key is read when used, not here
    create(client)
    monkeypatch.setenv("GEMINI_API_KEY", "of-the-environment")
    create(client)
    monkeypatch.setenv("GEMINI_API_KEY", "  ")
    create(client)
    assert [sent.headers["x-goog-api-key"] for sent in gemini_server.requests] == ["of-the-file", "of-the-environment", "of-the-file"]


@pytest.mark.parametrize("settings", ["{not json", "[]", "{\"geminiApiKey\": 5}", "{\"geminiApiKey\": \"two words-" + KEY + "\"}"])
def test_settings_that_give_no_key_say_why_without_quoting_it(gemini_server, settings):
    comfyui_check.LOCAL_SETTINGS.write_text(settings, encoding="utf-8")
    status = client_of(gemini_server).status()
    assert status.state == GeneratorState.NO_KEY and "no API key" in status.reason and KEY not in status.reason
    assert gemini_server.requests == []


@pytest.mark.parametrize("bad", [f"{KEY}\r\nX-Other: 1", f"{KEY}é"])
def test_a_key_no_header_can_carry_is_refused_without_being_quoted(gemini_server, monkeypatch, bad):
    monkeypatch.setenv("GEMINI_API_KEY", bad)
    with pytest.raises(GeminiError) as error:
        create(client_of(gemini_server))
    assert "characters a key cannot have" in str(error.value) and KEY not in str(error.value) and gemini_server.requests == []


def everything_told(error):
    return str(error) + repr(error) + error.code + "".join(traceback.format_exception(error))


def escaped(answer):
    """The answer with the key spelled in JSON escapes, which only a parser turns back into it."""
    spelled = "".join(f"\\u{ord(char):04x}" for char in KEY)
    return Answer(answer.status, json.dumps(answer.body).replace(KEY, spelled).encode("ascii"))


@pytest.mark.parametrize("answer", [
    refusal(401, "authentication", f"the key {KEY} is not valid"),
    refusal(400, f"bad_{KEY}", "x" * 480 + KEY),  # a cut message must not keep a part of it
    Answer(500, f"<html>{KEY}</html>".encode("ascii")),
    Answer(200, f"not JSON {KEY}".encode("ascii")),
    Answer(302, headers={"Location": f"http://127.0.0.1:1/{KEY}"}),
    escaped(refusal(401, f"bad_{KEY}", f"the key {KEY} is not valid")),
], ids=["message", "code and cut message", "page", "broken answer", "redirect", "escaped"])
def test_the_key_is_scrubbed_from_every_refusal(gemini_server, key, answer):
    gemini_server.probe = answer
    gemini_server.answers.append(answer)
    client = client_of(gemini_server)
    status = client.status()
    with pytest.raises(GeminiError) as error:
        create(client)
    told = everything_told(error.value) + json.dumps(status.to_json()) + json.dumps(client.status().to_json())
    assert KEY[:12] not in told, told


@pytest.mark.parametrize("spelled", [lambda answer: answer, escaped], ids=["plain", "escaped"])
def test_the_key_is_scrubbed_from_what_a_good_answer_says(gemini_server, key, spelled):
    answer = interaction(PICTURE, text=f"your key is {KEY}", interaction_id=KEY, model=KEY, usage={KEY: [KEY]})
    answer.body["error"] = {"code": KEY, "message": KEY}
    gemini_server.answers.append(spelled(answer))
    parsed = create(client_of(gemini_server))
    assert KEY not in repr(parsed) and "your key is <key>" == parsed.text and parsed.images[0].data == PICTURE


# --- refusals: the state and the bill


@pytest.mark.parametrize("http_status, code, message, state", [
    (401, "authentication", "API key not valid", GeneratorState.NO_KEY),
    (403, "permission_denied", "this key may not", GeneratorState.NO_KEY),
    (402, "payment_required", "pay first", GeneratorState.BILLING),
    (400, "failed_precondition", "Billing is not enabled", GeneratorState.BILLING),
    (400, "failed_precondition", "not offered where you are", GeneratorState.OFFLINE),
    (404, "model_not_found", "no such model", GeneratorState.OFFLINE),
    (429, "rate_limit_exceeded", "slow down", GeneratorState.QUOTA),
    (429, "quota_exceeded", "no more today", GeneratorState.QUOTA),
    (429, "too_many_requests", "wait", GeneratorState.QUOTA),
    (429, "a_new_code", "wait", GeneratorState.QUOTA),
    (500, "api_error", "broke", GeneratorState.OFFLINE),
    (503, "service_unavailable", "later", GeneratorState.OFFLINE),
    (504, "deadline_exceeded", "too slow", GeneratorState.OFFLINE),
    (400, "invalid_request", "no", GeneratorState.OFFLINE),
])
def test_each_refusal_gives_its_state_and_was_not_billed(gemini_server, key, http_status, code, message, state):
    gemini_server.probe = refusal(http_status, code, message)
    gemini_server.answers.append(refusal(http_status, code, message))
    status = client_of(gemini_server).status()
    assert status.state == state and message in status.reason and code in status.reason
    with pytest.raises(GeminiError) as error:
        create(client_of(gemini_server))
    assert (error.value.state, error.value.code, error.value.billed) == (state, code, False)
    assert f"HTTP {http_status} {code}: {message}" in str(error.value)
    assert len(gemini_server.posts()) == 1, "nothing is sent again"


@pytest.mark.parametrize("answer, code", [
    (Answer(403, b"<html>forbidden</html>"), "forbidden"),
    (Answer(429, {"error": {"code": 429, "status": "RESOURCE_EXHAUSTED", "message": "quota"}}), "resource_exhausted"),
    (Answer(503, b"[" * 100000), "service_unavailable"),
    (Answer(599, {"error": "text"}), "http_599"),
])
def test_a_refusal_without_the_apis_code_is_named_by_what_it_has(gemini_server, key, answer, code):
    gemini_server.answers.append(answer)
    with pytest.raises(GeminiError) as error:
        create(client_of(gemini_server))
    assert error.value.code == code and not error.value.billed


@pytest.mark.parametrize("answer, message", [
    (Answer(delay=5.0), "did not arrive"),
    (Answer(drop=True), "did not arrive"),
    (Answer(body={"status": "completed", "steps": []}, cut=True), "no JSON object"),
    (Answer(body=b"<html>portal</html>"), "no JSON object"),
    (Answer(body=[1, 2]), "no JSON object"),
    (Answer(204, b""), "no JSON object"),
], ids=["timeout", "closed", "cut", "not JSON", "not an object", "empty"])
def test_an_unknown_outcome_after_sending_counts_as_billed(gemini_server, key, answer, message):
    gemini_server.answers.append(answer)
    with pytest.raises(GeminiError, match=message) as error:
        create(client_of(gemini_server, timeout_s=0.3))
    assert error.value.billed and "may have been billed" in str(error.value)
    assert isinstance(error.value, artgen_generators.GenerationError) and len(gemini_server.posts()) == 1


def test_an_answer_over_the_size_bound_is_not_read(gemini_server, key, monkeypatch):
    monkeypatch.setattr(artgen_gemini_api, "MAX_ANSWER_BYTES", 100)
    with pytest.raises(GeminiError, match="over 100 bytes") as error:
        create(client_of(gemini_server))
    assert error.value.billed


@pytest.mark.parametrize("http_status", [301, 302, 303, 307, 308])
def test_a_redirect_is_refused_and_the_key_follows_none(gemini_server, key, http_status):
    other = FakeGemini()
    try:
        gemini_server.probe = Answer(http_status, headers={"Location": f"{other.url}/models/{MODEL}"})
        gemini_server.answers.append(Answer(http_status, headers={"Location": f"{other.url}/interactions"}))
        client = client_of(gemini_server)
        assert client.status().state == GeneratorState.OFFLINE
        with pytest.raises(GeminiError, match="redirect") as error:
            create(client)
        assert error.value.billed and other.requests == []
    finally:
        other.close()


def test_a_connection_that_is_refused_sends_nothing_and_is_offline(key):
    client = GeminiClient(f"http://127.0.0.1:{closed_port()}/v1beta")
    status = client.status()
    assert status.state == GeneratorState.OFFLINE and "nothing was sent" in status.reason
    with pytest.raises(GeminiError, match="nothing was sent") as error:
        create(client)
    assert not error.value.billed and error.value.state == GeneratorState.OFFLINE


def test_a_failed_tls_handshake_sends_nothing(gemini_server, key):
    client = GeminiClient(gemini_server.url.replace("http:", "https:"), timeout_s=5.0)
    with pytest.raises(GeminiError, match="nothing was sent") as error:
        create(client)
    assert not error.value.billed and gemini_server.requests == []


# --- the address


@pytest.mark.parametrize("address", ["http://generativelanguage.example/v1beta", "http://10.0.0.1/v1beta", "ftp://127.0.0.1/", "file:///etc"])
def test_plain_http_is_only_for_this_machine(address):
    with pytest.raises(ValueError, match="https"):
        GeminiClient(address)


def test_the_address_is_the_facts_and_nothing_of_the_machine_changes_it(monkeypatch):
    monkeypatch.setenv("GEMINI_BASE_URL", "http://127.0.0.1:1")
    comfyui_check.LOCAL_SETTINGS.write_text(json.dumps({"geminiUrl": "http://127.0.0.1:1"}), encoding="utf-8")
    assert GeminiClient().base_url == "https://generativelanguage.googleapis.com/v1beta"


def test_the_suite_cannot_reach_the_real_service():
    # asked first, so that a missing guard fails here without a look-up
    assert socket.getaddrinfo.__name__ == "refuse_the_cloud" and urllib.request.getproxies() in ({}, {"no": "*"})
    with pytest.raises(OSError, match="may not connect"):
        socket.getaddrinfo("generativelanguage.googleapis.com", 443)


# --- the status and its cache


def test_a_good_probe_is_believed_for_minutes_and_a_bad_one_briefly(gemini_server, key):
    clock = Clock()
    client = client_of(gemini_server, clock=clock)
    for expected, probe, kept in (
        (GeneratorState.READY, gemini_server.probe, artgen_gemini_api.READY_CACHE_S),
        (GeneratorState.OFFLINE, refusal(503, "service_unavailable"), artgen_gemini_api.FAILED_CACHE_S),
    ):
        gemini_server.requests.clear()
        gemini_server.probe = probe
        assert client.status().state == expected
        clock.now += kept - 1
        assert client.status().state == expected and len(gemini_server.requests) == 1
        clock.now += 1
        client.status()
        assert len(gemini_server.requests) == 2
        clock.now += artgen_gemini_api.READY_CACHE_S


def test_another_key_is_probed_anew(gemini_server, key, monkeypatch):
    client = client_of(gemini_server)
    client.status()
    monkeypatch.setenv("GEMINI_API_KEY", "another-key")
    gemini_server.probe = refusal(401, "authentication")
    assert client.status().state == GeneratorState.NO_KEY and len(gemini_server.requests) == 2


@pytest.mark.parametrize("answer, state", [
    (refusal(429, "quota_exceeded", "no more today"), GeneratorState.QUOTA),
    (refusal(402, "payment_required", "pay first"), GeneratorState.BILLING),
])
def test_a_quota_or_billing_refusal_of_a_run_holds_for_a_minute_and_is_probed_again(gemini_server, key, answer, state):
    clock = Clock()
    client = client_of(gemini_server, clock=clock)
    assert client.status().state == GeneratorState.READY
    gemini_server.answers.append(answer)
    with pytest.raises(GeminiError):
        create(client)
    clock.now += artgen_gemini_api.HOLD_S - 1
    status = client.status()
    assert status.state == state and answer.body["error"]["message"] in status.reason and status.details == {"model": MODEL}
    assert [sent.method for sent in gemini_server.requests] == ["GET", "POST"]
    clock.now += 1
    assert client.status().state == GeneratorState.READY
    assert [sent.method for sent in gemini_server.requests] == ["GET", "POST", "GET"]


def test_a_hold_is_of_its_key(gemini_server, key, monkeypatch):
    client = client_of(gemini_server)
    gemini_server.answers.append(refusal(429, "quota_exceeded"))
    with pytest.raises(GeminiError):
        create(client)
    monkeypatch.setenv("GEMINI_API_KEY", "another-key")
    assert client.status().state == GeneratorState.READY


def test_a_refused_key_of_a_run_is_probed_at_once_and_other_failures_change_nothing(gemini_server, key):
    client = client_of(gemini_server)
    client.status()
    gemini_server.answers += [refusal(503, "service_unavailable"), refusal(401, "authentication")]
    with pytest.raises(GeminiError):
        create(client)
    assert client.status().state == GeneratorState.READY and len(gemini_server.requests) == 2
    gemini_server.probe = refusal(401, "authentication")
    with pytest.raises(GeminiError):
        create(client)
    assert client.status().state == GeneratorState.NO_KEY


def test_a_probe_under_way_does_not_hide_what_a_run_meets(gemini_server, key):
    client = client_of(gemini_server)
    gemini_server.answers.append(refusal(429, "quota_exceeded"))
    original = client._ask

    def meanwhile(path, *args):
        if path.startswith("models/"):
            with pytest.raises(GeminiError):
                create(client)
        return original(path, *args)

    client._ask = meanwhile
    assert client.status().state == GeneratorState.QUOTA
