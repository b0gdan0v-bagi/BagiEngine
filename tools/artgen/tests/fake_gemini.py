"""A Gemini API on this machine: it records every request and answers from what a test put in. `interaction` and `refusal` make
the answers in the API's shape (tools/artgen/gemini/model.json)."""

import base64
import json
import threading
from dataclasses import dataclass, field
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from artgen_generators import tiny_png

# As long as a real key, and like no real one
KEY = "fake-Gemini_key-0123456789abcdefghijkl"
MODEL = "gemini-nano-banana-2.1"
USAGE = {
    "total_input_tokens": 100,
    "total_output_tokens": 1120,
    "output_tokens_by_modality": [{"modality": "image", "tokens": 1120}],
    "total_thought_tokens": 0,
}


@dataclass
class Answer:
    status: int = 200
    body: object = field(default_factory=dict)  # JSON, or bytes as they are
    headers: dict = field(default_factory=dict)
    delay: float = 0.0  # seconds before it is sent
    drop: bool = False  # the connection is closed without an answer
    cut: bool = False  # half the body is sent, under the length of the whole


@dataclass
class Received:
    method: str
    path: str
    headers: object  # email.message.Message: the names ignore case
    body: object  # the JSON of a POST, None of a GET


def interaction(*images, text=None, status="completed", usage=USAGE, mime="image/png", interaction_id="interaction-1", model=MODEL):
    """The answer of a create whose model output holds `images` (bytes) and `text`."""
    content = [{"type": "text", "text": text}] if text is not None else []
    content += [{"type": "image", "mime_type": mime, "data": base64.b64encode(image).decode("ascii")} for image in images]
    body = {"id": interaction_id, "model": model, "status": status, "steps": [{"type": "model_output", "content": content}]}
    if usage is not None:
        body["usage"] = usage
    return Answer(body=body)


def refusal(status, code, message="it is refused"):
    return Answer(status, {"error": {"code": code, "message": message}})


class FakeGemini:
    """`probe` answers every GET; a POST takes the next of `answers`, and a completed picture when there is none. `during(received)`
    runs while a POST is being answered."""

    def __init__(self):
        self.requests = []
        self.probe = Answer(body={"name": f"models/{MODEL}"})
        self.answers = []
        self.during = None
        self.closed = threading.Event()
        fake = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                fake.requests.append(Received("GET", self.path, self.headers, None))
                self.answer(fake.probe)

            def do_POST(self):
                body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                received = Received("POST", self.path, self.headers, body)
                fake.requests.append(received)
                if fake.during:
                    fake.during(received)
                self.answer(fake.answers.pop(0) if fake.answers else interaction(tiny_png(8, 8, (200, 60, 150))))

            def answer(self, answer):
                if answer.delay:
                    fake.closed.wait(answer.delay)
                if answer.drop:
                    self.close_connection = True
                    return
                payload = answer.body if isinstance(answer.body, bytes) else json.dumps(answer.body).encode("utf-8")
                try:
                    self.send_response(answer.status)
                    for name, value in answer.headers.items():
                        self.send_header(name, value)
                    self.send_header("Content-Length", str(len(payload)))
                    self.end_headers()
                    self.wfile.write(payload[:len(payload) // 2] if answer.cut else payload)
                except ConnectionError:
                    pass  # the client gave up

        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.url = f"http://127.0.0.1:{self.server.server_address[1]}/v1beta"
        threading.Thread(target=self.server.serve_forever, kwargs={"poll_interval": 0.05}, daemon=True).start()

    def posts(self):
        return [received for received in self.requests if received.method == "POST"]

    def close(self):
        self.closed.set()
        self.server.shutdown()
        self.server.server_close()
