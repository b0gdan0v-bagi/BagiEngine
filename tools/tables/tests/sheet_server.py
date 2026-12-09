"""A local HTTP server that plays Google Sheets for the tests of `fetch`: a table of answers by request path, the list of the requests it saw, a
route that never answers (the timeout) and redirects. Nothing here reaches the network."""

import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HANG = (0, {}, b"")  # a route with this answer is held open until the server stops, so the client times out
POLL_SECONDS = 0.01  # how often serve_forever looks for a stop; the default 0.5 s would be the cost of every test
HANG_LIMIT_SECONDS = 30  # a safety net: a handler never outlives a test by more than this

Answer = tuple[int, dict[str, str], bytes]


def csv_answer(body: bytes) -> Answer:
    return 200, {"Content-Type": "text/csv; charset=utf-8"}, body


class SheetServer:
    def __init__(self) -> None:
        self.routes: dict[str, Answer] = {}
        self.requests: list[str] = []  # the path and query of every request, in the order they came
        self.user_agents: list[str] = []
        self._stopped = threading.Event()
        owner = self

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self) -> None:  # noqa: N802 (the name http.server calls)
                owner.requests.append(self.path)
                owner.user_agents.append(self.headers.get("User-Agent", ""))
                answer = owner.routes.get(self.path, (404, {"Content-Type": "text/html"}, b"<html>not found</html>"))
                if answer is HANG:
                    owner._stopped.wait(HANG_LIMIT_SECONDS)
                    return
                status, headers, body = answer
                self.send_response(status)
                for name, value in headers.items():
                    self.send_header(name, value)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, format: str, *args: object) -> None:  # noqa: A002 (the signature of the base class)
                pass

        self._server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self._server.daemon_threads = True
        self._thread = threading.Thread(target=self._server.serve_forever, kwargs={"poll_interval": POLL_SECONDS}, daemon=True)

    @property
    def base_url(self) -> str:
        return f"http://127.0.0.1:{self._server.server_address[1]}"

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        self._stopped.set()
        self._server.shutdown()
        self._server.server_close()
        self._thread.join()

    def serve(self, path: str, body: bytes) -> None:
        self.routes[path] = csv_answer(body)

    def redirect(self, path: str, location: str, status: int = 302) -> None:
        self.routes[path] = (status, {"Location": location}, b"")
