# RoomServer Module Guidelines

## Overview

The `Rooms` hub on the network: a WebSocket server that feeds every text message of a client to `RoomHub` and sends what the hub says back. `Rooms` is the logic and the protocol (`Rooms/CLAUDE.md`), `RemoteControl` the transport (`WebSocketListener`, `RemoteControl/CLAUDE.md`); this module is the glue between them and knows no game. Namespace `BECore`; no static initializers, so it is linked as an ordinary static library (`RoomServerModule`; `BagiEngineTests` links it). Built only with `ENGINE_WITH_REMOTE_CONTROL` (the web build has no sockets). Module order: after `Rooms`.

Its `CMakeLists.txt` also builds the executable `BagiRoomServer` and registers the ctest entries `BagiRoomServerSmoke` (`tools/rooms/CLAUDE.md`) and `BagiRoomServerHostile` ("Threat model"); in an app's build, which does not build the executable, `ctest` lists it as skipped (exit code 77): expected.

Where to look first: `RoomWebSocketServer.h` and `RoomServerSettings.h` (the server and everything it is configured with), `RoomServerArgs.h` (environment and flags), `RoomServerMain.h` (`RunRoomServer`). `DemoCardGame.h` is the card game of the tests and of `--test-apps`, not for a product; its answers are reflected structs, so `src/Modules/RoomServer/src/RoomServer` is in `source_dirs` / `scan_dirs` of `BECoreModule` in `CI/meta_generator/reflection_targets.json`.

## A server main

An app's own server is a `main` that fills a `SeatedGameRegistry` and calls `RunRoomServer(registry, args)`; `server/main.cpp` (outside `src/`, so the module glob does not take it) is the model: `be_add_headless_executable(<Name> SOURCES main.cpp LINK RoomServerModule ...)`, the engine core with no window and no `Application`. `args` comes from `LoadRoomServerArgs(argc, argv)` or is filled by hand. `RunRoomServer` makes a console log sink in code (a server has no `LoggerConfig.xml`), prints `BagiRoomServer listening on ws://<address>:<port>` to stdout, flushed (a program that starts the server waits for that line), and ends with exit code 0 on SIGINT or SIGTERM (1 when it cannot listen). `BagiRoomServer` registers `cards` and `cards-leaky` only with `--test-apps`; without it the registry is empty and it exits 1.

Run: `build/<preset>/bin/BagiRoomServer --test-apps --port 0`.

**Settings.** The flags and their variables: `GetRoomServerUsage()` (`--help`) and the table of `tools/rooms/README.md`. The order is default, then variable, then flag (`--origin` on the command line replaces the list of the variable); an empty variable is unset; an unknown flag, a bad number or a bad variable is an error that names it (exit code 1). The traps:

- The handshake policy is always the public one, also with `--bind loopback`: `Host` only has to be there.
- `RoomServerSettings` has no shutdown grace of its own (0, so tests do not wait); the arguments have one.
- The profiler has flags (`--trace`, `--profiler`) and no variables: a hosting platform profiles nothing. It starts before anything listens, and the trace is written after `Stop()` has joined every thread; a file that cannot be written makes a clean run exit 1. A build without the profiler refuses either flag.
- `BAGI_ROOMS_TICKET_SECRET` turns accounts on (`.claude/rules/rooms-accounts.md`) and `BAGI_ROOMS_DATABASE` names the store of records (`.claude/rules/rooms-records.md`, "The server"; `RoomStore/CLAUDE.md`). Both are environment only, never a flag.

**Log** (what a hosting platform shows): `RunRoomServer` makes stdout line-buffered first and flushes it after each delivery of the log (the Windows CRT has no line buffering). It logs the effective settings, a line per connection, refusal and close, and the counts of connections and rooms when they changed, at most once per `statsLogInterval`. No secret, name, code or token is ever logged.

**Health:** a plain `GET /healthz` gets 200 `ok` (`RemoteControl/CLAUDE.md`, "Security"); the platform's health check needs it.

## Threads

- The listener's threads (`Room accept`, a reader and a writer per connection): `RemoteControl/CLAUDE.md`, "Threads". The reader threads push `Opened`, `Message` and `Closed` events into a queue.
- **One hub thread** (`Room hub`) owns the `RoomHub`, which is single-threaded: the hub is a local of the thread function, so nothing else can reach it. It takes the whole queue, feeds the hub in the order of the queue, then ticks it when the interval has passed, so a flood cannot starve the tick. The tick interval is real time; the time the hub sees is `settings.clock`.
- **One store thread** (`Room store`, a `RoomStoreWorker`) when there is a store and a ticket secret: the only caller of the store. Its results wake the hub thread and wait in the worker, outside the bounded queue. `Stop()` ends it after the hub thread.
- **Zones on the hub thread:** `Room open`, `Room message`, `Room close` (one event of that kind), `Room records` (one result of the store), `Room tick` (the whole tick part of the loop), `Room send` (`SendTo` / `BroadcastTo` / `CloseConnection`, inside the zone that caused it). The idle wait is outside every zone.
- **The queue is bounded** (events and bytes of text). A reader that finds it full waits, so it stops reading its socket, TCP slows the sender and memory stays bounded. `Stop()` wakes the waiting readers first (they end their connection), because the listener joins them.
- The `HubSink` runs on the hub thread. `send` only queues a text frame, copied from the hub's text, and never writes to a socket, so a slow client cannot stall the hub; a client whose queue passes `maxOutboxBytes` is dropped by its connection (the hub learns it from the `Closed` event). So is the recipient of a message over `maxOutboxBytes` by itself: the protocol cannot skip one. `broadcast` encodes one `WebSocketSharedFrame` for all its recipients, and `close` queues a close frame. For one connection the frames go out in the order the hub produced them; a message for a gone connection is dropped.
- A connection is reported to the hub (`Opened`, with `GetClientAddress()`, the forwarded one behind trusted proxies) **after** its handshake succeeded; one that does not complete it within `RoomServerSettings::handshakeTimeout` (a deadline for the whole request head, not per read) is cut and the hub never hears of it.
- **Liveness** (`pingInterval`, by `settings.clock`; 0 is off). The hub thread watches the byte counter of each connection: any byte is life, a pong too. A connection silent for `pingInterval` gets one WebSocket ping, one silent for twice that is aborted, which the hub learns as a `Closed` event, so the seat goes through the reconnect rules; without it a half-open connection would keep a seat "connected" and the table waiting. **A client has to answer pings** (a browser and the desktop `WebSocketClient` do; `RoomClient` leaves them to its transport and keeps its own `ping` / `pong` heartbeat, `RoomClient/CLAUDE.md`).
- `Stop()`: with `shutdownGrace` > 0 it first **drains**: close 1001 `server_stopping` on every connection, one that opens meanwhile included, and a wait on the real clock until all are gone or the grace has passed, with the hub thread and the readers still running. The grace matters only for a client that does not read, which is then cut. Then it wakes the readers, stops the listener (which joins them, so every `onClosed` has run) and joins the hub thread. After it returns no callback runs and nothing is sent. Safe twice and when never started. A started-again server has a new hub: the rooms are lost, and a client that reconnects gets `room_gone`.

## Close codes

What `HubSink::close(reason)` becomes on the wire (`GetRoomCloseCode`, also used by the tests' `HubWorld`; the reason is the close frame's text, `Rooms/CLAUDE.md`, "RoomHub"):

| Reason | Code |
|--------|------|
| `rate_limited`, `too_many_failed_joins` | 1008 (policy violation) |
| `server_full` | 1013 (try again later) |
| the server is stopping (`Stop()`, not the hub: `server_stopping`) | 1001 (going away) |
| anything else (`idle`, `replaced`) | 1000 |

The transport adds its own: 1009 for a message over `hub.maxMessageBytes` (checked at the frame header, before the message is buffered; the hub's check is the second line), 1003 for a binary message, 1002 for a protocol error.

## Limits

The table of defaults (sockets, rooms and failed joins per address, lobby timeout, outbox, message, handshake, silence) and what `_passAddress` turns on are in `.claude/rules/rooms-server-threats.md`; the hub's own limits are in `RoomLimits.h` (`Rooms/CLAUDE.md`, "Limits").

## Threat model

The server is public and every byte of a client is untrusted; each limit has a reason (threads, memory, CPU, code guessing). What is trusted, limited and out of scope, and how it is checked: `.claude/rules/rooms-server-threats.md`.

`Origin` keeps foreign **web pages** out: a browser always sends it, and a page that is not in `policy.allowedOrigins` gets a 403 (an empty list refuses every browser). It does not protect against a program, which sends no `Origin` or any it likes; what protects a room is its code and the token of a member (`RemoteControl/CLAUDE.md`, "Security").

## Hosting

- The Docker image of `tools/rooms/Dockerfile` (an app reuses it with `--build-arg SERVER_TARGET`) and the platform notes are in `tools/rooms/README.md`; `tools/rooms/docker_check.py` is its check.
- **TLS is not here**: the server speaks plain `ws://`; `wss://` is the proxy's job. Behind a proxy every client has the proxy's address, so the image sets `BAGI_ROOMS_MAX_PER_ADDRESS=0` and no trusted proxy hops (a header any client can send is a lie unless the proxy is known to set it): the owner turns the per-address rules on with `BAGI_ROOMS_TRUSTED_PROXY_HOPS` once the platform is known to append the real client as the last entry.
- IPv4 only (`Socket`). Linux is built and run in the Docker image (the gtest executables are not built there, so the stuck-client shutdown tests rely on macOS socket buffer sizes and are unchecked on Linux).

## Tests

In `tests/BECore/Rooms/`: `RoomServerArgsTest.cpp` (flags, a fake environment), `RoomWebSocketServerTest.cpp` (the server on port 0 against real sockets), `RoomServerScenarioTest.cpp` (whole hands with the demo games over real sockets), `RoomHostileTest.cpp` (the hub in memory) and `RoomServerHostileTest.cpp` (real sockets), the attacks that are not a hand. The bounded queue has no test of its own.

**The wire judge** (`WireJudge.h`) is the only eye of the socket tests, since the game is inside the server: a message to seat S may name the card ids of its own hand and of its `view.table`, any other id is a leak. A player's name (`lobby.seats[].name`, `rooms[].host`) is not judged: the player chooses it. It judges every text frame of every client, and there must be no masked or binary frame from the server. A negative control plays a hand on `cards-leaky` and fails if the judge finds nothing. `tools/rooms/smoke.py` plays hands against the executable from another process, with the judge ported to Python, and runs `BagiRoomClientProbe` (`tools/rooms/CLAUDE.md`).
