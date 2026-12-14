"""The requests a test of the gateway makes: bare ones over HTTP and those of an MCP client. Needs `mcp` (the test skips without it first)."""

import asyncio
import json

import httpx2
import mcp
from mcp.client.streamable_http import streamable_http_client

TIMEOUT_S = 30.0
ACCEPT = "application/json, text/event-stream"


def call_body(name: str, arguments: dict | None = None) -> dict:
    return {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": name, "arguments": arguments or {}}}


def post(url: str, token: str | None, body=None, timeout: float = TIMEOUT_S, **headers: str) -> httpx2.Response:
    """A request without an MCP client; `body` is a JSON value or the bytes themselves."""
    sent = {"accept": ACCEPT, "content-type": "application/json", **{name.replace("_", "-"): value for name, value in headers.items()}}
    if token is not None:
        sent["authorization"] = f"Bearer {token}"
    content = body if isinstance(body, bytes) else json.dumps(call_body("scene_tree") if body is None else body).encode()
    return httpx2.post(url, content=content, headers=sent, timeout=timeout)


def answered(response: httpx2.Response) -> str:
    """The text of the tool's answer."""
    assert response.status_code == 200, response.status_code
    return response.json()["result"]["content"][0]["text"]


def use(url: str, token: str, steps, mode: str = "auto"):
    """Runs `await steps(client)` with an MCP client that carries the token."""

    async def run():
        async with httpx2.AsyncClient(headers={"Authorization": f"Bearer {token}"}, timeout=TIMEOUT_S) as http:
            async with mcp.Client(streamable_http_client(url, http_client=http), mode=mode) as client:
                return await steps(client)

    return asyncio.run(run())
