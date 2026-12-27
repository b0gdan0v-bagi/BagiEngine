# RoomClient Module Guidelines

## Overview

The client of the rooms: what an app links to host or join a room on a room server (`Rooms/CLAUDE.md`, `RoomServer/CLAUDE.md`) and to play its seat. Two layers: `IRoomTransport` (`RoomTransport.h`), one polled connection (the desktop and the browser each have one), and `RoomClient` (`RoomClient.h`: every command, state and event), the protocol client over it. Namespace `BECore`; no static initializers, so it is linked as an ordinary static library (`RoomClientModule`). Built in **every** configuration, the web build included; with `ENGINE_WITH_REMOTE_CONTROL` it links `RemoteControlModule` for the desktop transport, and on Emscripten the SDK library `websocket.js` for the browser one (an app that links the module inherits both).

A component owns one `RoomClient` and polls it once per frame on the main thread ("A component in ten lines"); the outcome of a command is an event, and a command returns an error itself only when it cannot be sent. The client reads no game: `view` and `actions` stay the compact JSON text of the server, valid until the next `view`. `GetSession()` holds the **token, which is the player's secret**. An app's account ticket in a browser comes from `RoomPageTicket.h`.

## The transport contract

Everything is delivered on the calling thread by `PollEvent()`; **no callback ever runs on a network thread**. One transport serves one connection; after `Closed` the client makes a new one from the factory. Exactly one `Closed` follows each `Open()` that returned a value (a refused connect included: code 1006 and a reason), always the last event; an `Open` that returned an error means none. Freeing a `NativeRoomTransport` joins its reader, which may sit inside `getaddrinfo`, so it can take as long as one name lookup.

**Desktop (`NativeRoomTransport`).** `ws://host[:port][/path]`, and `wss://` through the system TLS (`RemoteControl/Tls/CLAUDE.md`). The certificate chain and the host name are always checked and nothing switches that off; a failure is not an `Open` error but the usual `Closed` 1006 whose reason says why. Only a platform without a TLS backend (Linux today) refuses `wss://` at `Open`, with an error that starts with `tls_unsupported` (the command returns it as `connect_failed`). No `Origin` header is sent, so a server whose `allowedOrigins` names only web pages still admits it. Limits and threads: `WebSocketClientSettings` (`RemoteControl/CLAUDE.md`).

**Browser (`EmscriptenRoomTransport`).** **Main thread only** (also in a threaded page): the callbacks of `emscripten_websocket_*` push into a queue without a lock, so `Open` and every other call come from the thread of the app's frame; the debug build asserts it. The page sends its own `Origin`, so the server's `--origin` list has to name it, and an `https://` page may open `wss://` only. The browser tells a script nothing of the closing handshake, of the server's pings or of why a connect failed. A script may close with 1000 or 3000..4999 only, so a binary or over-limit message ends the connection with 1000 and is reported as `Closed` 1003 / 1009 (`Abort`: 1006). `numBytes` of a received text counts its NUL. A callback cannot wait as the desktop reader does, so a text past a bound of the inbox, with the queue not empty, ends the connection with `Closed` 1009 `inbox full` after the texts queued before it (retried like any close but 1008). `SendText` refuses a text with a NUL or one past the send buffer's bound; another protocol passes its own limits to the constructor (`.claude/rules/control-web-link.md`). **Not run in a browser:** the room protocol, `wss://`, a binary or over-limit incoming message, `Close()` and Safari itself; those facts come from `libwebsocket.js` (plain `ws://` ran as the transport of the control link).

## Events

A `lobby` or `view` that is announced and not yet taken is not announced again (the getters hold the latest); a full queue drops the oldest event. A text that is not a well-formed server message is dropped with a log line and an `Error bad_server_message`; a type this client does not know is ignored (a newer server). A `lobby` or `view` outside the room, or for another room code, is dropped.

- **How the seat is learned.** `joined` and `view` name it, a `lobby` does not: it carries one change, so in the lobby phase a player whose seat is vacated has moved to the seat that turned human. A seat only asked for (`ChooseSeat`) is kept apart, in order, since the server answers in order: `GetSeat()` shows the newest one, `IsHost()` never does.

## Accounts

`Host` and `Join` take a ticket, `HasAccount()` says what `joined` answered (the contract: `.claude/rules/rooms-accounts.md`). The client holds a ticket only until its message is sent or the attempt ends: it is in no session and no log, and a return by token needs none. `RequestRecord` and `DeleteAccount`: `.claude/rules/rooms-records.md`, "The client".

## Heartbeat and reconnect

Time is the `now` of `Poll(now)`; a command knows no time, so a clock that a command starts (the connect timeout, the first loss of a `Resume`) is armed by the next `Poll`. The numbers are `RoomClientSettings` (a test passes small ones).

- **Heartbeat.** The room protocol `ping` / `pong`, not WebSocket's: a browser answers the server's pings itself and shows a script nothing of them. **Any** text is life, one that does not parse too. It runs whenever the transport is open, also while an attempt waits for `joined`.
- **Lost.** The transport's `Closed` outside our own `Disconnect()`, silence, or a connect that did not open in time. In a room it is `ConnectionLost {willRetry}` and the state `Reconnecting`; the room, lobby and view stay readable (the app may show them frozen) while commands that need the room are `wrong_state`. Without a room there is no reconnect: the attempt ends with `Closed`, and the app shows it.
- **Attempts.** Each new connection, with backoff, is a new transport that sends `join_room {code, token}` when it opens. No `Connected` event: the player was told once with `ConnectionLost`. `joined` is `Resumed`, and the lobby and view that follow replace the old ones. A seat that was held is the same seat; one a computer played comes back to the player at once (`Rooms/CLAUDE.md`).
- **Where it stops** (event `Closed`, state `Disconnected`; the code is in `RoomClientCloseReasons`):

| Cause | `Closed.code` | Session | Why it stops |
|-------|---------------|---------|--------------|
| `error` `bad_token` / `unknown_room` as the answer to the join | `room_gone` | forgotten | the server has no such room or member; asking again gives the same answer |
| any other `error` as the answer to the join | the error's code | kept | not a thing waiting can mend |
| `left {replaced}` (then the server's close) | `replaced` | forgotten | another device took the seat; two devices must not fight over it |
| close code 1008 | the server's reason (`rate_limited`, `too_many_failed_joins`) | kept | the client broke the limits; retrying is the same abuse |
| `reconnectGiveUp` (the server's abandoned-room time) after the first loss | `gave_up` | forgotten | the room is gone by now |
| an address or platform that cannot connect (`Open` fails) | `connect_failed` or `transport_unavailable` | kept | it does not get better by waiting |
| `Disconnect()`, `Leave()` | empty | `Disconnect` keeps, `Leave` forgets | the player's own decision |

Every other close retries, 1013 (server full) and a normal 1000 from the server included. `reconnect = false` turns the retry off: a lost connection is `ConnectionLost {willRetry = false}` then `Closed`.

**A main loop that runs on demand** (`BECore/Time/CLAUDE.md`) needs only the poll in every frame: `Poll` names the next moment a timer above acts (`WakeAt`), a command that leaves work for the next `Poll` asks for a frame, and both transports wake the loop for what arrives. A program without `CoreManager` is not told.

## The session

`RoomSession {url, room, token}` is valid from `joined` and kept through losses and `Disconnect()`; the app saves it where its platform keeps things and forgets it on `Closed` with `room_gone`, `replaced` or `gave_up` (the client has already cleared its own copy). `Resume(session)` makes the state `Reconnecting` at once, so the retry and stop rules above apply to a restart as to a drop, and a server that is not up yet is waited for. A second device that resumes the same session replaces the first.

## Allocations

`Poll()` with nothing to do allocates nothing. A message that arrives allocates; the steady sends are written without allocating, but the transport's copy of the frame still allocates.

## Tests

In `tests/BECore/Rooms/`: `FakeRoomTransport.h` is the scripted transport, which `RoomClientTest.cpp` drives on a `ManualClock`. `HubTransport.h` talks to a real `RoomHub` in memory (`HubWorld`: the demo games or an app's own, `Rooms/CLAUDE.md`, "Tests"), and `JudgedTransport.h` runs the wire judge on every text a client receives. `RoomClientSocketTest.cpp` uses the native transport and a real `RoomWebSocketServer`; the clients run on the real clock with a short backoff (the server's computers use the server's clock: with a manual one a `computerDelay` above 0 never elapses, so only the test that needs the grace uses it). The suite is run 20 times in a row when it changes (`--gtest_repeat=20`).

## A component in ten lines

```cpp
// member: RoomClient _client; Vector<RoomClientEvent> _events;   (one per app, made once)
// per frame, on the main thread:
_client.Poll();
_events.clear();
_client.DrainEvents(_events);
for (const RoomClientEvent& event : _events) {
    // Joined / Resumed: save _client.GetSession() (secret); LobbyChanged: redraw GetLobby(); ViewChanged: redraw GetViewText() / GetActionsText();
    // Error: show event.message; ConnectionLost: show "reconnecting" (willRetry); Closed: show it, forget the saved session on room_gone / replaced / gave_up
}
// a browse screen: _client.ListRooms(url, game) on a timer >= kListRefill, redraw GetRoomList() on RoomList, a click: _client.Join(url, room.room, name)
// a click: _client.ChooseSeat(n) / Start() / SendAction(<the i-th action of GetActionsText()>); at start-up with a saved session: _client.Resume(session)
```

`probe/main.cpp` (`BagiRoomClientProbe`, desktop only) is the same in a loop, the smallest client to copy from.

## Limits and what is left

- **Linux desktop `wss://`** has no backend: `IsTlsSupported()` is false there and `Open` refuses `wss://` (a Linux client reaches a hosted server through a proxy that speaks `ws://`, or in the browser build). A backend over the system's OpenSSL or GnuTLS is a later entry (`RemoteControl/Tls/CLAUDE.md`, "Adding a backend").
- **Not run:** Windows (`Socket::Connect` with `getaddrinfo`, the client threads, and the Schannel TLS backend, which has not even been compiled) and Linux are written and not run on the development machine; in a browser only the transport has run ("Browser" above): the first real page that uses `RoomClient` is the first run there of the protocol and of `RoomPageTicket`.
- IPv6 (the `Socket` is IPv4), a proxy setting, spectators and chat are not in scope.
