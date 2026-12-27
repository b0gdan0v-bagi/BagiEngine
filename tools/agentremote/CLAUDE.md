# Agent Remote Gateway

## Overview

The agent's tools for a client that speaks MCP over HTTP: an ASGI app that serves the **remote profile** of `tools/control/bagi_mcp_profiles.py` (`tools/control/CLAUDE.md`, "The tool profiles") over Streamable HTTP at `/mcp`, behind a bearer token per user. A token's calls reach that token's editor only: a control endpoint on this machine (`tools/control/CLAUDE.md`), or the editor page its user holds linked ("The tab link"). No model and no model key is part of it, and it imports no model backend. Needs `mcp` (`tools/control/requirements.txt`), which brings Starlette and uvicorn; uvicorn takes a page's WebSocket only with `websockets` beside it.

| File | Purpose |
|------|---------|
| `agentremote.py` | The command line: `issue`, `list`, `revoke` (standard library), `serve` (uvicorn) |
| `agentremote_app.py` | `create_app(verify, session=...)` and `Gateway`: the checks of a request and of an upgrade, the limits, the MCP app, the `EditorLink`s |
| `agentremote_tokens.py` | `TokenStore`, `TokenRecord`, `Verifier`; standard library only |
| `agentremote_link.py` | `TabHub`, the gateway's end of the control link (one linked tab per user), and `TabClient`, a `BagiControlClient` over a tab; standard library only |
| `tests/` | `.venv/bin/python -m pytest tools/agentremote/tests`: the app under uvicorn over fake control servers and fake pages (behind the bridge, or linked to a host; the latter need `websockets`), and a headless Debug `BagiStress` when it is built. `local_host.py` and `web_link_smoke.py`: "Running it" |

## Running it

1. **The editor to reach**, either of:
   - a web editor page (a web Debug build dials): `python3 tools/control/bagi_bridge.py`, then open the page with the query it prints (`.claude/rules/control-web-link.md`). The agent's edits show in the tab as it makes them;
   - a desktop editor: start it with `--editor --control`.
2. `python3 tools/agentremote/agentremote.py issue --user NAME --port 8765`, the port being the bridge's control port or the editor's. It prints the token once, and the line that adds the gateway to Claude Code; another client takes the same URL and `Authorization` header.
3. `.venv/bin/python tools/agentremote/agentremote.py serve [--port N] [--origin URL]` and run that line with the token in it.

`list` shows the tokens and `revoke ID` ends one, also under a running server. All take `--store FILE` (default `local.tokens.json` here, git-ignored). `serve` listens on 127.0.0.1 and refuses any other `--host`: opening the gateway to a network is the owner's step. `--public-host NAME` (repeatable) admits the `Host` a TLS front on this machine passes on. No browser origin is admitted without `--origin` (command-line agents send none). No log line of uvicorn or the SDK below a warning is printed, and there is no access log.

While a tab is closed, calls say the editor is not reachable. The first call after a reload may say so too, when no call came in between: it is the one that finds the old connection dead.

**The hosted link on this machine.** `serve` has no sessions, so no tab links to it. The reference host does what a site does around the gateway, over a packaged web editor build (`tools/web/build_and_deploy.py --preset web-editor` without `--deploy`):

```bash
.venv/bin/python tools/agentremote/tests/local_host.py --dist build/web-editor-dist    # prints the page to open and a token
$(python3 CI/scripts/setup_web_venv.py --python) tools/agentremote/tests/web_link_smoke.py --dist build/web-editor-dist
```

Its one user is whoever reaches it: loopback only, never a server for others. The smoke drives the page in a headless Chromium and needs the web build, so it is no ctest.

## Tokens

- A token reaches one editor: a **loopback** host and a port, or with neither the tab its user's page holds linked (`TokenStore.issue(user)`; the command line issues none, `serve` having no sessions). Anything else, one of the two alone included, is refused at issue and at read: the gateway must not become a way into the network behind it.
- The file holds a SHA-256, never a token; `issue` answers the token once. Mode 0600, written atomically, one writer at a time (two at once could bring a revoked token back): the OS locks `<file>.lock`, which stays, and drops the lock of a command that dies. Changing the store imports from `tools/artgen` and `tools/common`; verifying needs neither. It is read on every request, so a revocation holds from the next one. A file that does not parse denies everyone and is not written over.
- The app takes a `Verifier` (token text to its record, or None); the file store is one. A site with accounts passes its own. The hooks of a host (`verify`, `session`) may be plain or `async` and run on the event loop, so one that does I/O is `async`.

## What a request goes through

In this order, all before the body is read: `Host` (a name of `allowed_hosts`, any port; 421), `Origin` (none, or one of `allowed_origins`; 403), `Authorization: Bearer` (401 with `WWW-Authenticate: Bearer` and no detail; no OAuth metadata is advertised), the token's requests per minute (429 with `Retry-After`), `POST` alone (405). Then the body size (413) and, for `tools/call`, a slot of the calls running per token and in all (429). The limits are constants of `agentremote_app.py`, each a keyword of the factory.

- **Failed authentications:** over the limit a further bad request answers 429. A live token is never refused by it, so one broken client does not lock the others out; guessing needs no throttle against random tokens. There is one window for all peers.
- **A slot** is held until the request is answered, so a hung editor keeps its token's slots also after the client has gone. That rests on the SDK answering JSON, not a stream. A tool runs only for a request a slot was taken for, so a body the two parsers read differently is refused, not run uncounted.
- The calls in all stay below the worker threads of anyio: hung editors never leave another token's call without a thread.
- **Connected links of one editor** are capped (`LINKS_PER_EDITOR`, under the clients the bridge takes): a call over it closes the least recently used link of a token with no call running, so tokens that were revoked never keep a new one out.

## The tab link

The gateway is the other end of the control link for a hosted editor page: the protocol of `.claude/rules/control-web-link.md`, with a hello that has no token. `session` (ASGI scope of an upgrade to the user's id, or None) says whose page it is; without it no tab can link. A token record with no host and port reaches the tab of `record.user`, which has to be the id `session` answers.

An upgrade goes through, in this order: the path below `root_path` (`/link` alone), `Host`, `Origin` (**required** and in `allowed_origins`: the browser sends the cookie with an upgrade a foreign page asks for), `session`, room for a tab. A refusal closes before the accept, and the page tries again; only a missing session is accepted and then closed with 1008 `sign_in`, so the page stops. No query parameter is read.

- **One tab per user.** A newer one replaces it (1008 `replaced`): refusing the newer would lock a user out behind a half-open connection, since a page does not retry after 1008.
- **Close codes of a link:** 1008 `bad_hello`, `flood` (messages that answer no request, pushes included, over a number per minute; they are dropped) or `replaced`; 1002 `bad_message`; 1009 `too_big`; 1013 `busy` (the last room was taken meanwhile); 1001 `stopping`.
- **A call without its tab** (none linked, gone, replaced) fails at once; one that gets no answer in time (a hidden tab runs no frame) fails as for a desktop editor. An answer that is not the answer of the request under way, or one no response can carry (a lone surrogate), drops that channel alone.
- **A request over the control API's limit** as it goes to the page (JSON escaping grows it) is refused and not sent: the page's transport would drop the whole link.
- The limits are `TabLimits` of `agentremote_link.py` (the keyword `tab_limits` of the factory).
- **One process** holds the tabs, in memory: a second one behind the same address would not see them.

## What is never read or logged

- The gateway reads `Host`, `Origin` and `Authorization`; a host's `session` gets the whole scope of an upgrade, the cookie with it. The MCP app is given `content-type`, `accept` and the `mcp-` headers, so no cookie, key or credential reaches it or a tool.
- The logger `agentremote` has a line per tool call (token id, tool, outcome), per link of a tab (the reason it ended, no user), for a record it refuses and for a store that does not parse: no token, header, body or message of a page. The SDK's own lines quote client text, so while a request is served only their logger, level and exception type are left. A server that runs the app keeps its access log off.

## Why stateless, why no group

- **Stateless Streamable HTTP:** there is no MCP session id to steal, and none that outlives a revocation.
- **No edit group:** an HTTP client has no end of a turn, and an open group locks the scene for the person and every other client. Each write is its own history step.

## Fuzzing

`tests/agentremote_fuzz.py` (ctest `BagiAgentRemoteFuzz`, every run) drives the app in process, with no socket and no WebSocket library: HTTP requests over a fake editor (`tests/corpus/`), then tab links while a call of the page's user waits and a second user's tab is linked (`tests/corpus/link/`, `agentremote_fuzz_link.py`). Each half replays its seeds and then mutations of them, the same ones every run; `BAGI_FUZZ_ITERATIONS` lengthens a run and files as arguments replay those alone.

- **A finding of a request:** an exception out of the app, a 5xx, no whole answer, an editor reached without the token, the token in a log line, a good call no longer answered at the end.
- **A finding of a link:** an exception out of the app, an error of the tab's client that is not one of its own, a call or a link that does not end in time, a status other than 200, a link without the session and the allowed `Origin`, a second user's tab that gets more than its own call, a token or a session in a log line, a good link no longer served at the end.

A request seed is text: `METHOD target`, header lines, an empty line, the body; `@TOKEN@` is the live token, and a seed named `<x>.no-token` must get 401 where another must get past the gate. The form of a link seed is in the docstring of `agentremote_fuzz_link.py`; `<x>.refused` must not link and another must. `fix-<what>` is the input of a finding: each fix adds one.

## Mounting

The contract of a host, a site with accounts that serves the editor page and the gateway on one origin (`tests/local_host.py` is one in small):

- **Mount at `/agent`** (`MOUNT_PATH`: the page dials `/agent/link` of its own origin) `create_app(verify, session=..., allowed_hosts=..., allowed_origins=...)`. A server that sends the ASGI lifespan events starts the app; a mounted app gets none, so the host enters `run()` for as long as it serves (once per app).
- **`verify(token)`** answers a `TokenRecord` with **no host and no port** (one with them reaches an endpoint of the server's own machine; the gateway checks every record itself and answers 403 to one that names anything but a loopback host and a port), or None. `user` is the site's stable account id, the same one `session` answers; `id` is stable and one per token (limits, links and log lines go by it). Store tokens as hashes (`digest`); the host's own page issues and revokes them.
- **`session(scope)`** answers that account id from the cookie of the upgrade, or None. Both answer approved accounts only, and a lookup that does I/O is `async`.
- **`allowed_hosts` and `allowed_origins`** are those of the public origin: the defaults admit the loopback and no browser.
- **The front** passes `Host`, `Origin`, `Authorization`, `Cookie` and the WebSocket upgrade through.
- **One process** serves the pages and the calls.
- **The server** takes messages of `TabLimits.page_message_bytes` and pings its WebSockets (uvicorn does both by default, with `websockets` installed), keeps **no access log** and holds the logger of its WebSocket library above DEBUG, where `websockets` writes every header, the cookie included.
- **Code:** the app imports from `tools/agentremote`, `tools/control` (its `tests/png_reader.py` too), `tools/schema` and `tools/shots` of this repository, side by side; the packages are those of `tools/control/requirements.txt`.
- **Every page of that origin is trusted with the link:** any script there can open it with the visitor's session and hand its own page to that user's agent. Pages with other people's content or scripts belong on another origin.
