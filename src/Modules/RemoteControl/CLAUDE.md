# RemoteControl Module Guidelines

## Overview

The WebSocket transport, both halves, an HTTP client, a small HTTP server of the loopback, and over it the editor's MCP server and a server of the files of a page. The transports do not know what a message means.

- **Server half:** `WebSocketListener` (accept thread, connections, limits, handshake policy). The control API's server (`WebSocketServer`) is a listener on `127.0.0.1` whose `onMessage` is `ControlService::Post()` (the text passes as it is; checking is the control service's, `BECore/Control/CLAUDE.md`), posted as the connection's `ControlClient` (opened in `onOpen`, closed in `onClosed`; `.claude/rules/control-activity.md`), and whose event sink is a broadcast. A loopback development tool, off by default: `--control` (`Control/CLAUDE.md`, "Starting the API").
- **Client half:** `WebSocketClient` (`ws://`, and `wss://` through `Tls/`, `Tls/CLAUDE.md`).
- Players use the same transport: `RoomServer` takes the server half, an app's `RoomClient` the client half.

Built only with `ENGINE_WITH_REMOTE_CONTROL` (default ON, OFF on the web); without it `--control` stops the app with `Control API: not available in this build`. The sockets being built does not start the server: an app serves the API in a release build only when it declares `CONTROL_SERVER` (`cmake/CLAUDE.md`, "The control server"). Module order: after `TaskSystem`, before `SDL`; links `BECoreModule` and `EventsModule` only (plus the platform socket and TLS libraries); no static initializers, so no `WHOLE_ARCHIVE`.

**Where to look:** the header of each class holds its contract. The handshake, the frame parser, the HTTP request and response readers and `Sha1` have no sockets, so protocol rules are tested there.

## Security

The control API can play, reset and quit the app, so the default `HandshakePolicy::loopbackOnly` admits only the person at this machine:

- Binds `127.0.0.1` only. No token: any local process can connect (accepted: off by default).
- `Host` must name this machine, port allowed: defeats DNS rebinding (403). What names it is `IsLoopbackHost()` (`BECore/Utils/HostAddress.h`), the one rule of the engine, for `Origin` and the HTTP client's token too.
- `Origin`, when present, must be an `http(s)://` loopback page. Browsers always send it, programs do not: a web page cannot connect, a script can. The `null` origin (`file://`) is refused.
- At most `WebSocketServer::kMaxConnections`, handshakes included (503 beyond). `kHandshakeTimeout` is one deadline for the whole handshake; `kMaxHandshakeBytes` caps the request head.
- **Public mode (`loopbackOnly = false`), for the room server:** its secret is the room token, no cookies. The fields are those of `HandshakePolicy`, how an `Origin` matches the allow list is told at `IsOriginAllowed()` (`WebSocketHandshake.h`). **`Origin` guards against pages only**: a program sends none, or any it likes. A refusal quotes the origin (`QuoteForMessage()`). `healthPath` answers a plain `GET` before those checks, with no `onOpen`.
- **`trustedProxyHops` = N (0 = off):** behind a proxy every socket has the proxy's address, so the per-address limit would see one client. With N > 0 the client is the N-th entry **from the right** of `X-Forwarded-For` (several headers are one list); left entries are never read. Set N only when exactly N appending proxies stand in front (a smaller N believes the client); a missing, short or non-IP header keeps the socket's address. `GetClientAddress()` is the peer until the handshake is accepted, then the forwarded one; the per-address check runs once, before the 101 (503).
- A message is at most the limit of the transport (the control server passes `ControlService::kMaxRequestBytes`, a listener with none `kWebSocketDefaultMaxMessageBytes`). The parser checks the length in the frame header, so a client cannot make it buffer more; after a violation it takes no more bytes. Fuzzed (`tests/Fuzz/CLAUDE.md`).

## The local HTTP server

For a tool of this machine that speaks HTTP (an agent's MCP client). Unlike the control API it asks for a token: what is behind it changes the person's project, and any program or page of the machine can reach a port.

- **Who is admitted** is judged from the head, before a byte of the body is taken (`CheckLocalRequest()` in `HttpRequest.h` has the order and the statuses): `Host` of this machine, **no `Origin` at all**, loopback pages included (no page is a client), a bearer token the owner's `acceptsToken` takes (compare with `IsSameSecret()`), then `POST` of the one path. A token never appears in an error message or a log line.
- **Framing is strict**, so that whatever follows the body is never read as another request: one connection carries one request.
- **Stop with a waiting handler:** a handler usually waits for the main thread, which stops the server. So `Stop()` calls the handler's `wake()` before it joins (`HttpServerHandler`).
- **Stop with an answer under way:** a request that is read is answered before its connection is cut, within `stopGrace`: the call that ends or restarts the editor was answered just before.

## The page server

`PageServer` serves one folder to the browsers of this machine, so that a web page can be tried before it is put on a host: `HttpServer` under the `Pages` kind of `HttpLocalPolicy`.

- **A browser holds no token**, so it reads and nothing else: `GET` and `HEAD`, no body. `Host` must name this machine (DNS rebinding), and an `Origin`, when there is one, must be a loopback page. The `Tool` kind, the default, stays as strict as above.
- **A path is judged before the disk is asked** (`PagePathOfTarget()`: each segment decoded alone), and then by its canonical form, so a link that leads out of the folder is a 404 like a `..`.
- **A file is never read whole** (`HttpResponse::file`): a project's pack is as large as its content, and the send deadline is long for the same reason.
- **Types** are those of `tools/web/serve.py`, so a page tried here behaves as on that server; `application/wasm` is what lets the browser compile while it downloads. `Cache-Control: no-cache`: the names are the same in every export.
- **No isolation headers:** the carried player is single-thread. A threaded page needs `serve.py`.

## The HTTP client

`HttpClient::Send()` is one connection, one request, one answer (the editor's Todo tab asks the todo store). An answer is a stranger's, read as strictly as a request and within the `kMaxHttpResponse*` limits (the body limit is its owner's). A `404` or a `422` is a returned `HttpClientResponse`; only what gave no answer is an `HttpClientError`.

- **Blocking, no thread of its own:** a main thread never calls it.
- **The token** is `HttpClientRequest::bearerToken` only, so no log line that quotes headers holds it. `Send()` refuses it over `http://` to a host that `IsLoopbackHost()` does not take before it connects; no error text holds the token, the request or the server's text.
- **No redirect, decompression, keep-alive or proxy.**
- **`https://` needs a TLS backend** (macOS, Windows; on Linux `Tls` with `tls_unsupported`). The certificate check is the backend's and never off (`Tls/CLAUDE.md`); tests pass `HttpClientSettings::tls.factory` with the fake backend.

## The editor's MCP server

`--mcp` (`.claude/rules/control-startup.md`), the MCP panel's Start MCP and the preference `autostartMcp` turn it on; Stop MCP ends it (`StopMcpServerRequestEvent`), which drops the issued tokens. What is said over it: `BECore/Mcp/CLAUDE.md`. `ControlServerHost` (`src/Application/`) owns it, only in a build with the editor.

- One `POST` is one message and its answer: 200 with the JSON, or 202 with nothing for a notification. No session and no event stream. `prompts/*` are answered from the table, as `guide` is: no editor call.
- **An issued client** keeps its changes in an edit group, one history step named after the client; when it opens and commits is in `McpServer.h`.
- **Two kinds of token.** The **lasting** one (client `mcp`) is kept in `mcp-token` of the editor's user folder, readable by the user alone, so a setup a person writes by hand from that file survives a restart (the text the MCP panel copies holds an issued token, which does not). A deleted file, or one others can read, makes a new one. **Issued** ones (`IssueClient()`) live in memory only and are revoked by name, but pass to the program of a relaunch (`ExportHandover()`, `RestoreClients()`; `.claude/rules/control-startup.md`, "Relaunch"), except those issued with `McpClientLifetime::EndsWithEditor` (the chat windows' `terminal-<n>`): their chats end with the old editor, so a handed over token would stay with no window to revoke it. Neither is ever logged.
- **What it serves** is `assets/mcp/editor.json` (`tools/control/CLAUDE.md`, "The tool profiles"); contracts: `.claude/rules/control-editor-api.md`.
- **The journal** (`McpJournal.h`): each `tools/call` is a JSON line `{t, client, tool, params, ok, result|error, ms}` in a file of the run, and a Console line of the category `Agent`. A call that timed out or met a closing server is a failure there. A revoked or evicted client leaves the per client tally; a call it has running at that moment may tally it once more. No token is in it. A failed call is an Info line, and so is the 405 a client's opening GET gets: the warnings and errors an agent counts with `log_since` are the app's own.

## Protocol

One text message is one request, one response is one text message, JSON (`Control/CLAUDE.md`, "Protocol"); pushed events are text messages too.

- Client frames must be masked, RSV zero, control frames at most 125 bytes and unfragmented. A text message may be fragmented; a ping between fragments is answered at once. Violation: close 1002; over the limit: 1009; binary message: 1003.
- A close frame is answered with the same code and the connection ends. Then the server ends its sending direction and drains what the client still sends for a bounded time (`Socket::FinishSending`): closing over unread data is a reset that destroys the close frame on the client's side. Only `RoomWebSocketServer` pings (`RoomServer/CLAUDE.md`, "Threads").
- Responses of one connection keep request order; events go to every open connection between them as one shared frame (`BroadcastText`).
- **Deviation from RFC 6455 5.6:** text is not checked for UTF-8; invalid JSON gets `parse_error` and the connection stays open.
- The handshake's request target is ignored: any path opens the same endpoint.
- The head of a handshake, on both sides, obeys the line rules of the HTTP readers (`HttpText.h`); its one leniency, a bare LF, is in `WebSocketHandshake.h`.

## Threads

- **Listener:** one accept thread and one refusal thread. `Accept()` polls in short slices because closing a listening socket does not wake a blocked `accept()` everywhere. It answers `Failed` for a broken or shut down listener only: a lack of descriptors or buffers passes, so it waits inside the call and the accept loops go on. A refused client is answered by the refusal thread (a bounded queue; beyond it a refused socket is closed without an answer), and drained before the close, so one that says nothing never holds up the accept loop. A close frame that does not reach the client in `closeTimeout` gets the connection cut.
- **Per connection:** a reader thread (handshake, frames, then the handler) and, after the handshake, a writer thread sending from a queue; only the writer sends, and a client that does not read fills its queue and is dropped while nobody else slows down (`WebSocketConnection.h`). A queued frame counts its bytes plus `kQueuedFrameCostBytes` and one pong waits at a time, so neither tiny messages nor a flood of pings grow the queue past what the cap says. A frame over the cap by itself is nobody's failure to read: it is not queued and the connection stays (the control server answers `response_too_large` under the call's id). `WebSocketServer::GetClientCount()` is valid from any thread.
- No socket of `Socket` passes to a program the process starts (close on exec, not inheritable on Windows), so no launcher has to see to it: a child that outlived the server would keep its port.
- **Windows, loopback:** `Socket::Connect` sends no SYN again to 127.0.0.0/8, where nothing is lost on the way, so a closed port is refused at once. So is a connect beyond a listener's backlog, which is why a loopback `Socket::Listen` there queues as many as a public one. Other addresses keep the system's retries. A client of another program is not affected.
- A response is queued by the `ReplyFn`, which holds an `IntrusivePtr` of the connection, so replying after the client left is safe.
- **Zones** (profile build): `WS read` (the parser's `Feed` and `Pop` of one chunk, never the blocking `Receive`), `WS dispatch`, `WS encode` (a `Queue*` call and `WebSocketSharedFrame::MakeText`), `WS write` (one frame's `SendAll`: a slow client shows there). The writer's wait on its queue is outside every zone.
- **Stop:** `Stop()` drops what is still queued, so an owner that has just answered calls `Flush()` first. It joins all threads and no handler runs after it, so **a handler never calls `Stop()`**, and a blocking handler is woken by its owner first. Call the control server's `Stop()` **before** `ControlService::Shutdown()` (`Application::Cleanup()` does; the event sink is removed first). `Start()` and `Stop()` belong to one thread (the control server's: the main one).
- **Client:** a reader and a writer thread, and **nothing is called back: the owner polls the events with `PollEvent()` on its own thread**, so an app component needs no lock. Each queued event is followed by `WakeMainLoop()` (`BECore/Time/CLAUDE.md`, "Wakes"). The connection's life, limits and close rules: `WebSocketClient.h`.

## Using it

`build/macos-debug/bin/BagiStress --control` listens on `ws://127.0.0.1:8765` (`--control-port=N`). Clients: `tools/control/CLAUDE.md`; what listens: `lsof -nP -iTCP:8765 -sTCP:LISTEN`.

## Tests

`tests/BECore/`, a `<Name>Test` per class; the rules of the page policy are in `HttpRequestTest`. `HttpClientTest` runs a scripted loopback server and, like the `wss://` cases of `WebSocketClientTest`, uses the fake TLS backend for `https`; `WebSocketServerTest`'s thread plays the main thread and calls `Drain()`. The TLS tests: `Tls/CLAUDE.md`.
