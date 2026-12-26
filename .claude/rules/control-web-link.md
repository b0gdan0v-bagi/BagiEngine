---
paths:
  - "tools/control/bagi_bridge.py"
  - "tools/control/tests/fake_page.py"
  - "tools/control/tests/test_bridge.py"
  - "src/Application/ControlLink*"
  - "tools/web/web_app.py"
  - "tools/web/tests/web_control_smoke.py"
  - "tools/web/tests/test_web_app.py"
  - "tests/BECore/ControlLinkTest.cpp"
  - "src/Modules/RoomClient/src/RoomClient/EmscriptenRoomTransport.*"
  - "tools/agentremote/agentremote_link.py"
---

# The control link: an app in a browser page, and the bridge or a host's gateway

A page cannot listen on a port, so the direction is reversed: the page dials `tools/control/bagi_bridge.py` on the same machine, and the bridge offers the control endpoint of a desktop app (`src/Modules/RemoteControl/CLAUDE.md`), so `BagiControlClient`, `AppSession.connect` and the MCP server need nothing of their own. A hosted page dials the gateway of its own host instead ("The hosted mode"). The bridge parses no JSON but the hello: requests and answers pass byte for byte. A change of the protocol changes the bridge, the page's end of the link and the remote gateway's end (`tools/agentremote/agentremote_link.py`) together.

```bash
python3 tools/control/bagi_bridge.py [--control-port 8765] [--page-port 8766] [--token T] [--origin URL ...]
```

It prints the query to open the page with, and exits with 2 on a bad argument or a taken port (the control port is checked at the start too). From Python, `Bridge` runs in a thread of its own; port 0 is allowed there.

## The link protocol

One WebSocket, text messages only. The page opens `ws://localhost:8766` by default; the bridge ignores the path.

| Message | From | Meaning |
|---------|------|---------|
| `{"bagiControlLink":1,"token":"<token>"}` | page, first, nothing before it | the hello; the token is 1 to 128 of `A-Z a-z 0-9 _ -`, the object has no other member |
| `<channel> <request text>` | bridge | a request, one space, then the text as the client sent it |
| `<channel>` | bridge | that control connection ended |
| `<channel> <response text>` | page | the answer to a request of that channel; dropped silently when the channel has gone |
| `0 <push text>` | page | a push for every control client |

`<channel>` is a decimal from 1, one per control connection, never reused in a run of the bridge.

**The bridge closes the page** with:

- 1008 and the reason `bad_token`, `bad_hello` (no hello in 5 s, not that object, another version, a binary message) or `busy` (a page is linked already: two tabs must not fight over one bridge). The token is judged before `busy`, so a stranger learns nothing about the link.
- 1002 for a later message that is not `<channel> <text>`; 1009 for one over the size limit; 1011 `control_port` when it cannot listen on its control port; 1001 when it stops.

The page retries after every close but 1008: after 1 s, doubling to 10 s, and from 1 s again after a connection that opened. On 1008 it stops and logs the reason once, as a Warning.

**Limits:** a request is at most `ControlService::kMaxRequestBytes` (the bridge closes that client with 1009). The page receives up to that plus the channel prefix and sends up to `WebSocketServer::kMaxOutboxBytes`; a send its transport refuses aborts the link, which then retries. Before the hello the bridge takes no more than `MAX_HELLO_BYTES` (1009).

## The page's end

```
?controlToken=<token>[&control=<port or ws:// address>][&controlClock=manual]
```

- **Only a web Debug build dials** (`web-debug`, `web-editor`; `BE_CONTROL_LINK`, `cmake/BagiPlatformOptions.cmake`). No option adds it to another build.
- `controlToken` is the switch of the bridge, `control=host` that of the hosted mode. Without `control` the page dials the bridge's default page port; `controlClock=manual` is what `--manual-clock` is to a desktop app, from the first frame on. Values are taken as written (no percent-decoding) and the first of a repeated parameter counts. A query that cannot be read is one warning: the page does not dial and keeps the real clock.

`ControlLink` (`src/Application/`; the browser's half is `ControlLinkPage`) is polled once a frame, before `ControlService::Drain()`, the idle pass of the manual clock included, and runs on any `IRoomTransport`, so `ControlLinkTest` drives it on the desktop over the rooms' fake one.

- An answer goes out only on the connection its request came on. A later reply is dropped, one after `Stop()` or the link's destruction too (`ControlService::Shutdown()` answers late): a restarted bridge counts its channels from 1 again, so an old answer would reach a stranger.
- The link holds the service's event sink only while it is connected.
- Each channel is a connection client of the service (`control-activity.md`), so `client_hello`, the journal and the touch record work as with a desktop app: opened by its first request (a connection that has sent nothing is unknown to the page), closed by its notice or with the link's connection.
- A message without a channel aborts the connection like a refused send (a script cannot close with 1002), and what the transport still holds of it does not run.
- A failed dial also puts one error of the browser's own into its console, which no script can silence: a page with no bridge shows one per retry. `localhost` reaches the bridge's 127.0.0.1 in Chromium and WebKit.
- One Info line per outage, and the one Warning of a 1008: a QA run reads warnings as findings. The token is never logged.
- `ControlLink::kTransportLimits` are the `RoomTransportLimits` the browser transport of a link takes; its defaults are those of the rooms. The desktop transport takes them only from a caller that passes them (the remote editor).

**What a linked page does not do as a desktop app does:**

- A hidden tab runs no frame: requests wait until it is shown again.
- `record_start`, `replay`, `profiler_dump`, `state_dump` and `state_load` answer `unsupported`: their files would be in the page's memory, where no client can reach them.

## A browser app as an executable

`tools/web/web_app.py` stands where an app executable is expected: `AppSession.launch`, `bagi_play.py`, `/qa`, the monkey and `run_smoke` of `smoke.py` start it with an app's flags.

```bash
python3 tools/web/package.py build/web-debug/bin build/web-control-dist/debug --app BagiStress
BAGI_WEB_DIST=build/web-control-dist/debug python3 tools/control/bagi_play.py tools/web/web_app.py <scenario>
BAGI_WEB_DIST=build/web-control-dist/debug .venv/bin/python tools/web/tests/web_control_smoke.py --exe tools/web/web_app.py --window --startup-timeout 120
```

It serves the dist with `serve.py`, runs the bridge on the control port with a token of its own, opens the page and copies the browser's console to stdout, so the engine's log lines are the "app's" log. It exits 0 when the page says the app ended (after `quit`), 1 when the page aborted, threw, crashed or was closed (a `[Fatal] web_app:` line says which) or the port is taken, 77 without a dist, Playwright or the browser. A page that never dials (a release build) is not noticed: the harness's start-up timeout ends it. The variables (`BAGI_WEB_DIST`, `BAGI_WEB_BROWSER`, `BAGI_WEB_HEADED`) and the flags are in its docstring; the Playwright venv is that of `tools/web/tests/CLAUDE.md`. It starts as a script through its first line, which Windows does not do.

**The desktop editor attaches to a page** through the bridge as to a desktop app: `--attach=ws://127.0.0.1:<control port>` (`src/Widgets/RemoteEditor/CLAUDE.md`, "Trying it by hand"). The control port takes the editor like any other client, so it listens only once the page is linked and the editor retries until then. `scene_save` in a page writes into the page's memory and answers `persistent: false`: the scene is lost on a reload. `tools/control/tests/attach_smoke.py --app-exe tools/web/web_app.py` checks the pair.

**Against a headless desktop app**, a harness meets:

- `status.window.headless` is false and `set_window` is `not_headless`; `--window` and `--density` size the browser's viewport at the start. `screenshot` works (the canvas as the app drew it).
- `--editor` and every other flag are refused (exit 2). A `web-editor` page is the editor by its build, so `imgui_find` works on its dist, but nothing that passes `--editor` or `--content-overlay` (an editor scenario, the editor charters) runs on a page.
- The browser's renderer is not the software one: a `reference` picture taken on a desktop does not match.

Run in headless Chromium and Playwright's WebKit with `BagiStress` and the `BagiDemo` editor page; Safari itself, a headed window and a hosted `https` page have not run.

## The hosted mode

`?control=host` makes the page dial the gateway its own host mounts at `/agent` (`tools/agentremote/CLAUDE.md`, "The tab link"). With `controlToken` or `controlClock` the query cannot be read.

- **Address:** `wss://<the page's location.host>/agent/link`. The path is a constant and nothing of the address comes from the query. An `http:` page dials `ws://` for a loopback host alone.
- **Hello:** `{"bagiControlLink":1}` with no `token`: the session cookie the browser sends with the upgrade says whose page it is.
- **Refused before the accept** (another path, `Host`, `Origin`, no room for a tab): the page sees a failed dial and retries.
- **Closed with 1008**, so the page stops: `sign_in` (no session), `bad_hello`, `flood`, and `replaced` (a newer tab of the same user wins, where the bridge refuses the newer page). Every other close is retried.

## The control side

- **The port listens only while a page is linked.** When the page goes, the listener closes and every client is closed with 1001, so a client sees what it sees of a desktop app that is not running or has quit. It opens again for the next page.
- It answers as the desktop server does (`RemoteControl/CLAUDE.md`, "Security" and "Protocol"): the same handshake refusals, connection limit and close codes. One addition: text that is not UTF-8 closes that client with 1007, because a browser ends a connection that brings it such text, and one client would take the link away from all.
- A client that does not read is dropped when its queue passes `kMaxOutboxBytes` and holds nobody up. A page that is behind holds the sending clients back instead: nothing of theirs is dropped and memory stays bounded.

## Security

The link gives whoever holds the other end the whole control API of the page's app.

- Both listeners of the bridge bind 127.0.0.1 only.
- The query names a loopback `ws://` address only (`localhost`, `127.0.0.1`; not `[::1]`, where the bridge does not listen), and the one other address a page dials is its own host's: anyone can craft a link to a hosted page, and it must not hand the app to their machine.
- A hosted link stands on the host's session, on an `Origin` the gateway requires and matches exactly (a foreign page's upgrade carries the cookie too) and on the fixed path. A crafted link can at most link a signed-in user's page to that user's own tokens.
- A page is linked only when all of these hold: `Host` names the loopback (DNS rebinding); `Origin` is there and is an `http(s)` page of the loopback or one named with `--origin` (scheme, host and port exact), else 403; the hello has the token, compared with `hmac.compare_digest`. `Origin` keeps foreign sites out, not programs, and any local development server is a loopback origin: the token is what makes it the page the person opened.
- The token is random unless `--token` gives it. The bridge prints it once, in the page query, and logs it nowhere.
- The control side has no token, as the desktop server: any local process may connect.
