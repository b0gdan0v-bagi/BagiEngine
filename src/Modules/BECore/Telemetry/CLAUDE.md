# Telemetry

The app's channel to its makers: `Telemetry` (`Telemetry.h`) takes typed records and keeps them as sealed pieces. An app opts in with `Open(TelemetryOptions)`; nothing is recorded before that, nor while the consent is not `Granted`. No byte goes to a network.

**Thread:** main thread only.

## What a record may hold

A record is a `BE_EVENT`; its reflected fields become `data`. It leaves the device, so it holds no name, address, token, file path or text a person typed. The only identity is the install id, a random number made at the first grant.

## The piece format

A piece is UTF-8 JSON lines, every line ending in `\n`; its address is `(stream, index)`. The number `kTelemetryFormatVersion` names this format.

| Line | Content |
|------|---------|
| 0 | `{"event":"start","version":1,...}` with `stream` (32 lower-case hex, one per run), `index`, `install` (32 hex), `app`, `appVersion`, `engine`, `platform` (`SDL_GetPlatform()`), `started` (Unix seconds of the session) and `dropped` (the events this run had lost when the piece began) |
| 1.. | `{"event":"<type name>","t":<seconds since the session began>,"data":{...}}` |

A receiver must accept gaps in `index`: a piece pushed out by the limits or dropped by a deny is never sent.

## Limits

`TelemetryLimits` holds them. A piece is sealed when the next line does not fit; a line that does not fit an empty piece is dropped and counted. Over the total of the sealed pieces the oldest goes and its events are counted. `Send` with warm buffers allocates nothing; sealing allocates.
