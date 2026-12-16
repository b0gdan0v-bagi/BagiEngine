# RemoteControl Module Guidelines

## Overview

The WebSocket transport, both halves, a small HTTP server of the loopback, and the editor's MCP server over it. The transports do not know what a message means.

- **Server half:** `WebSocketListener` (accept thread, connections, limits, handshake policy). The control API's server (`WebSocketServer`) is a listener on `127.0.0.1` whose `onMessage` is `ControlService::Post()` (the text passes as it is; checking the request is the control service's, `BECore/Control/CLAUDE.md`), posted as the connection's `ControlClient`, opened in `onOpen` and closed in `onClosed` (`.claude/rules/control-activity.md`) and whose event sink is a broadcast. The control API is a development tool on loopback, not player networking; it is off by default and `Application` starts it with `--control` (flags: `Control/CLAUDE.md`, "Starting the API").
- **Client half:** `WebSocketClient` (`ws://`, `wss://` through `Tls/`, `Tls/CLAUDE.md`).
- Players use the same transport: `RoomServer` takes the server half, a game's `RoomClient` the client half.

Built only with `ENGINE_WITH_REMOTE_CONTROL` (default ON, OFF on the web); without it `--control` stops the game with `Control API: not available in this build`. Module order: after `TaskSystem`, before `SDL`; links `BECoreModule` and `EventsModule` only (plus the platform socket and TLS libraries); no static initializers, so no `WHOLE_ARCHIVE`.

| File | Purpose |
|------|---------|
| `Sha1` | only for the handshake |
| `WebSocketHandshake` | server side of the handshake under a `HandshakePolicy`, health check, responses, `HeaderHasToken`; the case, trim and port helpers of both sides are `BECore/Utils/AsciiText.h` (the old names stay one merge as deprecated forwarders) |
| `WebSocketUrl` | `ParseWebSocketUrl()` (IPv6 refused), `GetHostHeader()` |
| `WebSocketClientHandshake` | client side of the handshake |
| `WebSocketHttpHead` | `ReadHttpHead()`: reads an HTTP head under one deadline, for both sides of the handshake |
| `WebSocketFrame` | `EncodeFrame()` / `AppendFrame()` (one reserve and one copy of the payload, into a new vector or the caller's), `WebSocketFrameParser` (masked client frames by default; `WebSocketPeer::Server` reads a server's); `PopView()` hands out a `WebSocketMessageView` into the parser's own buffers (unmasked in place, valid until the next `Feed()` / `Pop()` / `PopView()`), `Pop()` is the same plus a copy |
| `Socket` | move-only IPv4 TCP socket, POSIX or Winsock behind one interface; `Listen` on every address (`SocketBind::AnyAddress`) uses a larger backlog than on the loopback; `Connect` does a blocking `getaddrinfo`, then connects in `kWakeInterval` slices that watch `cancel` and the deadline |
| `WebSocketConnection` | one client: socket, capped send queue (a `Fifo`; a frame is its own bytes or a `WebSocketSharedFrame`), handshake, id, addresses |
| `WebSocketListener` | accept and refusal threads, connections and their limits, reader loop (ping, pong, close, binary and protocol errors handled here); a `WebSocketHandler` (`onOpen`, `onMessage`, `onClosed`) gets the rest; `onMessage` gets a `WebSocketMessageView` valid for the call only (a handler that keeps the text copies it); `BroadcastText` encodes once and queues the shared frame on every open connection under the listener's lock |
| `WebSocketServer` | the control API's server (limits are its `k*` constants) |
| `HttpRequest` | one HTTP/1.1 request without a socket: `ParseHttpRequestHead()`, the local policy (`HttpLocalPolicy`, `CheckLocalRequest()`), `HttpRequestReader` over the bytes as they arrive, `IsSameSecret()` |
| `HttpResponse` | `HttpResponse`, `HttpError`, `BuildHttpResponse()` |
| `HttpServer` | the server over them ("The local HTTP server") |
| `McpServer` | `HttpServer`, `BECore/Mcp` and the control service together, and the token ("The editor's MCP server") |
| `McpJournal` | the record of an agent's calls: a file and the Console's `Agent` lines ("The editor's MCP server") |
| `WebSocketClient` | `Open(url, settings)`, `SendText()`, `Close()`, `Abort()`, `PollEvent()`; limits in `WebSocketClientSettings`; without a TLS backend `wss://` is refused with an error starting `tls_unsupported`; every event it queues is followed by `WakeMainLoop()`, so a main loop that sleeps polls it (`BECore/Time/CLAUDE.md`, "Wakes") |
| `Tls/` | `ITlsStream`, `ClientStream`, the backends: `Tls/CLAUDE.md` |

Handshake, frame parser and `Sha1` have no sockets: protocol rules are tested there.

## Security

The control API can play, reset and quit the game, so the default `HandshakePolicy::loopbackOnly` admits only the person at this machine:

- Binds `127.0.0.1` only. No token: any local process can connect, accepted for a tool that is off by default.
- `Host` must be `127.0.0.1`, `localhost` or `[::1]` (port allowed): defeats DNS rebinding (403).
- `Origin`, when present, must be an `http(s)://` loopback page. Browsers always send it, programs do not, so a web page cannot connect and a script can. The `null` origin (`file://`) is refused.
- At most `WebSocketServer::kMaxConnections`, handshakes included (503 beyond). `kHandshakeTimeout` is one deadline for the whole handshake, not per read; `kMaxHandshakeBytes` caps the request head.
- **Public mode (`loopbackOnly = false`), for the room server**: its secret is the room token, not the page, and it has no cookies. `Host` is only required to be present (behind a proxy the public name is unknown; rebinding gains nothing without ambient credentials). `Origin`, when present, must equal an entry of `allowedOrigins` (`IsOriginAllowed()`: scheme and host case-insensitive, default port equal to none, empty path or `/` only, no `userinfo@`, no suffix or wildcard match; `*` allows all, for development; `null` only by its own entry). An empty list refuses every browser and admits programs: **`Origin` protects against pages, never against a program**; `allowMissingOrigin = false` refuses those too. Refusals quote the offending `Host` / `Origin` through `QuoteForMessage()` (printable, bounded). `healthPath` (public mode, empty = off) answers a plain `GET <path>` without `Upgrade` with `200 ok` before `Host` and `Origin` are checked, no `onOpen`; with `Upgrade` it is a normal handshake. All other handshake checks apply in both modes.
- **`trustedProxyHops` = N (0 = off)**: behind a proxy every socket has the proxy's address, so the per-address limit would see one client. With N > 0 the client is the N-th entry **from the right** of `X-Forwarded-For` (several headers are one list): the right entries are your proxies', the client's own left entries are never read. Set N only when exactly N proxies stand in front. A missing header, too few entries or a non-IP entry keeps the socket's address. `GetClientAddress()` is the peer until the handshake is accepted, then the forwarded one; with N > 0 the per-address check runs once, after the handshake and before the 101 (503, no `onOpen`), atomically with setting the address, counting admitted connections only.
- A message is at most the limit of the transport: the control server passes `ControlService::kMaxRequestBytes`, one given no limit takes `kWebSocketDefaultMaxMessageBytes`. The parser checks the length announced in the frame header, so a client cannot make it buffer more; after a violation it drops what it held and takes no more bytes. Fuzzed: `tests/Fuzz/CLAUDE.md`.

## The local HTTP server

For a tool of this machine that speaks HTTP (an agent's MCP client). Unlike the control API it asks for a token: what is behind it changes the person's project, and any program or page of the machine can reach a port.

- **Who is admitted** is judged from the head, before a byte of the body is taken (`CheckLocalRequest()` has the order and the statuses): `Host` of this machine (DNS rebinding), **no `Origin` at all**, loopback pages included (no page is a client; a browser sends it with every `POST`), a bearer token the owner's `acceptsToken` takes (compare with `IsSameSecret()`; it runs on the connection threads), then `POST` of the one path. A token never appears in an error message or a log line.
- **Framing is strict** (CR LF only, one `Content-Length`, no `Transfer-Encoding`, no folded or repeated headers that count): one connection carries one request, so whatever follows the body is never read as another.
- **Threads:** an accept thread and one thread per connection; the handler's `answer()` runs on the latter and may block. The accept thread also cuts a connection that does not take its answer in time. Over the connection limit a client gets a 503 on a thread of its own, and beyond as many of those it is closed without an answer, so the accept loop never waits for a client.
- **Stop with a waiting handler:** a handler usually waits for the main thread, which is the one that stops the server. So `Stop()` calls the handler's `wake()` before it joins, and `wake()` has to stay in force for a wait that begins afterwards.

## The editor's MCP server

`--mcp` (`.claude/rules/control-startup.md`), the Chat panel's Start MCP and the preference `autostartMcp` turn it on; Stop MCP ends it (`StopMcpServerRequestEvent`), which drops the issued tokens; what is said over it: `BECore/Mcp/CLAUDE.md`. `Application` owns it, only in a build with the editor.

- One `POST` is one message and its answer: 200 with the JSON, or 202 with nothing for a notification. No session and no event stream.
- The calls of the lasting token are posted as the local client `mcp`, one for all of them, so they run in the order they arrive and the Activity panel and the edit history name them.
- **A turn of the editor's chat** (`BeginTurn()` / `EndTurn()`, `src/Widgets/AgentChat/CLAUDE.md`, "The runner") has a token of its own, dead once the turn ends, and its calls are another client's (`agentchat`). The server keeps them to one history step with `edit_begin` / `edit_commit`, asking `history` before each write whether the group is still open. A turn's calls are settled one at a time and posted under the turn's lock: none lands after the commit that `EndTurn()` posts.
- A connection's thread waits for the main thread, for at most `McpServerSettings::callTimeout`; then the answer is a refusal of the call's id that says the call may still run (it stays queued). A tool's own wait (`job_status` `wait`, 30 s) is parked in the service: no timeout, no held call. `Stop()` ends the waits, so it comes before `ControlService::Shutdown()`.
- **Three kinds of token**, all compared with `IsSameSecret()` against every entry. The **lasting** one (client `mcp`) is made once and kept in `mcp-token` of the editor's user folder, readable by the user alone, so an agent's setup line survives a restart; deleting the file, or a mode that lets others read it (`IsPrivateFile`), makes a new one. **Issued** ones (`IssueClient(prefix)`, any thread) are one client each, named `<prefix>-<n>` (`n` never reused), in memory only, revoked by name (`RevokeClient`), at most `kMaxIssuedClients` (the oldest goes) and gone with the server. A **turn's** is above. None is ever logged.
- **What it serves** is `assets/mcp/editor.json` (no Python at run time): content (scene, documents, scripts), context (`editor_selection`, `viewport_screenshot`), commands and panels (`editor_commands`, `editor_command`, `editor_panels`, `editor_panel_set`), jobs (`job_status`, `job_cancel`, `job_list`), play and log, and the `guide`; a tool is a control method, under its name or a renamed one. Contracts: `.claude/rules/control-editor-api.md`; the texts and the table's source: `tools/control/CLAUDE.md`.
- **The journal** (`McpJournal`, `McpServerSettings::journal`): each `tools/call` is a JSON line `{t, client, tool, params, ok, result|error, ms}` in `<folder>/mcp-<local date-time>.jsonl` (private mode, made at the first call, the oldest beyond `maxFiles` removed, 4 MiB then one `{"truncated":true}`) and a logger line of the site `Modules/Agent/McpJournal`, so the Console category is `Agent`. The connection thread that served the call writes it, timed to the end of the wait (a timeout and a closing server are failures); it reads no header, so no token is in it. A write error is one warning and ends the file.

## Protocol

One text message is one request, one response is one text message, JSON (`Control/CLAUDE.md`, "Protocol"); pushed events are text messages too.

- Client frames must be masked, RSV zero, control frames at most 125 bytes and unfragmented. A text message may be fragmented; a ping between fragments is answered at once. Violation: close 1002; over the limit: 1009; binary message: 1003.
- A close frame is answered with the same code and the connection ends. After its close frame the server ends the sending direction and discards what the client still sends until the client closes, for at most a second (`Socket::FinishSending`): closing over unread data is a reset, which destroys the close frame on the client's side. Neither the listener nor the control server pings; `RoomWebSocketServer` pings silent connections and drops those that do not answer (`RoomServer/CLAUDE.md`, "Threads"), which is why `WebSocketClient` answers a ping at once.
- Responses of one connection keep request order (`ControlService` runs them in order, one writer sends them in order); events go to every open connection between them, as one `WebSocketSharedFrame` encoded once (`WebSocketListener::BroadcastText`).
- **Deviation from RFC 6455 5.6:** text is not checked for UTF-8; text that is not valid JSON gets `parse_error` from the control service and the connection stays open.
- The handshake's request target is ignored: any path opens the same endpoint.

## Threads

- **Listener:** one accept thread and one refusal thread. `Accept()` polls in short slices because closing a listening socket does not wake a blocked `accept()` everywhere; `Stop()` waits at most one slice for it. A refused client is answered by the refusal thread (a bounded queue; beyond it a refused socket is closed without an answer), so one that says nothing never holds up the accept loop.
- **Closing is bounded:** a close frame has the listener's `closeTimeout` to reach the client, and the accept loop cuts a connection over it, so a client that does not read cannot keep two threads and a slot.
- **Per connection:** a reader thread (handshake, frames, then the handler) and, after the handshake, a writer thread sending from a queue. The handler runs on the reader, so its calls for one connection never overlap, and `onClosed` runs exactly once per connection that had `onOpen`, after the writer stopped (also when `Stop()` ended it). `WebSocketServer::GetClientCount()` is an atomic raised in `onOpen` and lowered in `onClosed`: valid from any thread, 0 after `Stop()`.
- **Zones** (profile build, one per frame or message): `WS read` (the parser's `Feed` and `Pop` of one chunk, never the blocking `Receive`), `WS dispatch` (`HandleMessage` with the handler), `WS encode` (a `Queue*` call), `WS write` (the writer's `SendAll` of one frame), so a slow client shows in `WS write`. The writer's wait on its queue is outside every zone.
- Only the writer sends. A response is queued by the `ReplyFn`, which holds an `IntrusivePtr` of the connection (`RefCountedAtomic`: the last holder may be any thread), so replying after the client left is safe.
- A client that does not read fills its queue; at `maxOutboxBytes` it is dropped, and nobody else slows down. A `WebSocketSharedFrame` (immutable, `RefCountedAtomic`) is one encoding queued on many connections with `QueueShared`: each connection counts its full size against its own cap, and the last writer to finish with it frees it. The `Queue*` calls and the writer run under `BE_MEM_TAG(Network)`, so the allocation profiler attributes the queues.
- Connection ids are a listener counter, never reused (not even after a restart). Limits count unfinished connections, handshakes included; the 503 text is a setting (the default names no product); `maxConnectionsPerAddress` 0 is off.
- **Winsock:** `shutdown()` does not wake a thread blocked in `recv()` / `send()` there, and `closesocket()` from another thread races with the handle. So a connected `Socket` is non-blocking on Windows: `Receive()` and `SendAll()` wait with `WSAPoll` in `kWakeInterval` slices and check the flag `ShutdownBoth()` sets, and `Receive()` keeps its timeout itself. On POSIX the calls block and `shutdown()` wakes them; the interface is the same. `WSAStartup` runs once per process; a failure is logged once and the sockets then fail on their own.
- `Stop()` shuts the sockets down (waking every blocked thread) and joins all threads; no handler runs after it returns, so **a handler must not call `Stop()`**, and a handler that blocks must be woken by its owner first. Call the control server's `Stop()` **before** `ControlService::Shutdown()` (`Application::Cleanup()` does; the event sink is removed first). `Start()` and `Stop()` belong to one thread (for the control server, the main thread).
- **Client:** a reader thread (connect and TLS handshake with a cancel flag, opening handshake, read loop) and a writer thread started and joined by the reader. With `wss://`, `handshakeTimeout` is one deadline for lookup, TCP, TLS and the opening request. **Nothing is called back: events (`Opened`, `Text`, `Closed`) are polled with `PollEvent()` on the owner's thread**, so a game component needs no lock.
  - Exactly one `Closed` per successful `Open()`, and it is the last event (1006 with a reason for a refused connect, failed handshake, drop or abort; else the close frame's code). The first recorded reason wins (`Close(code)` over the server's answer, an abort's reason over the read error it causes).
  - The next `Open()` or the destructor aborts, wakes every wait (socket, outbox, inbox, close wait) and joins; a `getaddrinfo` in progress is the one wait it cannot wake.
  - Frames are masked in the writer with a fresh key per frame from one `std::random_device`, used by the reader for the handshake key first and by the writer after, never concurrently. The writer encodes into one member buffer it refills for every frame (capacity kept, so one 1 MiB message leaves 1 MiB held); the queues are `Fifo`s, and the reader copies a message from the parser's view once, into its event.
  - A full inbox stops the reader (pings wait too); the server's queue then fills and the server drops the client at its own cap.
  - After a queued close frame nothing follows; the writer waits `closeTimeout` for the reader to end, then aborts.
- Logging from these threads is fine; lines appear at the next frame's flush.

## Using it

```bash
build/macos-debug/bin/BagiStress --control                  # ws://127.0.0.1:8765 (add --control-port=N)
.venv/bin/python -c "
import sys; sys.path.insert(0, 'tools/control')
from bagi_control_client import BagiControlClient
with BagiControlClient() as c: print(c.call('get_state'))"
```

Clients (Python client, MCP server, smoke and scenario tests): `tools/control/CLAUDE.md`. `websocat ws://127.0.0.1:8765` works too. What listens: `lsof -nP -iTCP:8765 -sTCP:LISTEN`.

## Tests

`tests/BECore/`: `Sha1Test`, `WebSocketHandshakeTest`, `WebSocketFrameTest` (pure), `SocketTest`, `HttpRequestTest` (pure), `HttpServerTest`, `McpServerTest` (`HttpTestClient.h` is their raw client), `WebSocketListenerTest`, `WebSocketClientTest`, `WebSocketServerTest` (on free ports; `WebSocketTestClient.h` is the shared raw client), `Tls/` (`Tls/CLAUDE.md`); the `wss://` cases of `WebSocketClientTest` run over the fake TLS backend. `WebSocketServerTest`'s thread plays the main thread and calls `Drain()` while it waits.

**Not yet run on Windows:** the client and `AnyAddress` / peer-address paths of `Socket.cpp`, `WebSocketClient`, `WebSocketListener` / `WebSocketConnection` and the room server; never checked there: `smoke.py --window` and the Vulkan backend. Schannel: `Tls/CLAUDE.md`.
