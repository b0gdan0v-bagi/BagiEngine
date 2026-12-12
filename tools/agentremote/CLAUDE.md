# Agent Remote Gateway

## Overview

The agent's tools for a client that speaks MCP over HTTP: an ASGI app that serves the **remote profile** of `tools/agentchat/agentchat_mcp.py` (`tools/agentchat/CLAUDE.md`, "The agent's tools") over Streamable HTTP at `/mcp`, behind a bearer token per user. A token's calls reach that token's editor only, a control endpoint on this machine (`tools/control/CLAUDE.md`). No model and no model key is part of it, and it imports no backend of the chat. Needs `mcp` (`tools/control/requirements.txt`), which brings Starlette and uvicorn.

| File | Purpose |
|------|---------|
| `agentremote.py` | The command line: `issue`, `list`, `revoke` (standard library), `serve` (uvicorn) |
| `agentremote_app.py` | `create_app(verify, ...)` and `Gateway`: the checks, the limits, the MCP app, one `EditorLink` per token |
| `agentremote_tokens.py` | `TokenStore`, `TokenRecord`, `Verifier`; standard library only |
| `agentremote_link.py` | `TabHub`, the gateway's end of the control link (one linked tab per user), and `TabClient`, a `BagiControlClient` over a tab; standard library only |
| `tests/` | `.venv/bin/python -m pytest tools/agentremote/tests`: the app under uvicorn over fake control servers, a fake page behind the bridge, and a headless Debug `BagiStress` when it is built |

## Running it

1. **The editor to reach**, either of:
   - a web editor page (a web Debug build dials): `python3 tools/control/bagi_bridge.py`, then open the page with the query it prints (`.claude/rules/control-web-link.md`). The agent's edits show in the tab as it makes them;
   - a desktop editor: start it with `--editor --control`.
2. `python3 tools/agentremote/agentremote.py issue --user NAME --port 8765`, the port being the bridge's control port or the editor's. It prints the token once, and the line that adds the gateway to Claude Code; another client takes the same URL and `Authorization` header.
3. `.venv/bin/python tools/agentremote/agentremote.py serve [--port N] [--origin URL]` and run that line with the token in it.

`list` shows the tokens and `revoke ID` ends one, also under a running server. All take `--store FILE` (default `local.tokens.json` here, git-ignored). `serve` listens on 127.0.0.1 and refuses any other `--host`: opening the gateway to a network is the owner's step. No browser origin is admitted without `--origin` (command-line agents send none). No log line of uvicorn or the SDK below a warning is printed, and there is no access log.

While a tab is closed, calls say the editor is not reachable. The first call after a reload may say so too, when no call came in between: it is the one that finds the old connection dead.

## Tokens

- A token reaches one editor, a **loopback** host and a port. Anything else is refused at issue and at read: the gateway must not become a way into the network behind it.
- The file holds a SHA-256, never a token; `issue` answers the token once. Mode 0600, written atomically, one writer at a time (`<file>.lock`: two at once could bring a revoked token back). It is read on every request, so a revocation holds from the next one. A file that does not parse denies everyone and is not written over.
- The app takes a `Verifier` (token text to its record, or None); the file store is one. A site with accounts passes its own.

## What a request goes through

In this order, all before the body is read: `Host` (a name of `allowed_hosts`, any port; 421), `Origin` (none, or one of `allowed_origins`; 403), `Authorization: Bearer` (401 with `WWW-Authenticate: Bearer` and no detail; no OAuth metadata is advertised), the token's requests per minute (429 with `Retry-After`), `POST` alone (405). Then the body size (413) and, for `tools/call`, a slot of the calls running per token and in all (429). The limits are constants of `agentremote_app.py`, each a keyword of the factory.

- **Failed authentications:** over the limit a further bad request answers 429. A live token is never refused by it, so one broken client does not lock the others out; guessing needs no throttle against random tokens. There is one window for all peers.
- **A slot** is held until the request is answered, so a hung editor keeps its token's slots also after the client has gone. That rests on the SDK answering JSON, not a stream. A tool runs only for a request a slot was taken for, so a body the two parsers read differently is refused, not run uncounted.
- The calls in all stay below the worker threads of anyio: hung editors never leave another token's call without a thread.

## What is never read or logged

- The gateway reads `Host`, `Origin` and `Authorization`. The MCP app is given `content-type`, `accept` and the `mcp-` headers, so no cookie, key or credential reaches it or a tool.
- The logger `agentremote` has a line per tool call (token id, tool, outcome) and one for a store that does not parse: no token, header or body. The SDK's own lines quote client text, so while a request is served only their logger, level and exception type are left. A server that runs the app keeps its access log off.

## Why stateless, why no group

- **Stateless Streamable HTTP:** there is no MCP session id to steal, and none that outlives a revocation.
- **No edit group:** an HTTP client has no end of a turn, and an open group locks the scene for the person and every other client. Each write is its own history step.

## Fuzzing

`tests/agentremote_fuzz.py` (ctest `BagiAgentRemoteFuzz`, every run) sends the app requests in process over a fake editor: the seeds of `tests/corpus/`, then mutations of them, the same ones every run; `BAGI_FUZZ_ITERATIONS` lengthens a run and files as arguments replay those alone. A finding is an exception out of the app, a 5xx, no whole answer, an editor reached without the token, the token in a log line, or a good call no longer answered at the end.

A seed is a request as text: `METHOD target`, header lines, an empty line, the body; `@TOKEN@` is the live token. A seed named `<x>.no-token` must get 401 and another must get past the gate, but for `fix-<what>`, the input of a finding: each fix adds one.

## Mounting

A server that sends the ASGI lifespan events starts the app. A host that mounts it gets none: it enters `run()` for as long as it serves (once per app) and passes its own `allowed_hosts` and `allowed_origins`.
