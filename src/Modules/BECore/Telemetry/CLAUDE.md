# Telemetry

The app's channel to its makers: `Telemetry` (`Telemetry.h`) takes typed records and keeps them as sealed pieces. An app opts in with `Open(TelemetryOptions)`; nothing is recorded before that, nor while the consent is not `Granted`. The engine has no transport of its own: an app, or a test, hands one to `SetTransport`, and `Update(now)` drives it.

**Thread:** main thread only.

## What a record may hold

A record is a `BE_EVENT`; its reflected fields become `data`. It leaves the device, so it holds no name, address, token, file path or text a person typed. The only identity is the install id, a random number made at the first grant.

## The piece format

A piece is UTF-8 JSON lines, every line ending in `\n`; its address is `(stream, index)`. The number `kTelemetryFormatVersion` names this format.

| Line | Content |
|------|---------|
| 0 | `{"event":"start","version":1,...}` with `stream` (32 lower-case hex, one per run), `index`, `install` (32 hex), `app`, `appVersion`, `engine`, `platform` (`SDL_GetPlatform()`), `started` (Unix seconds of the session) and `dropped` (the events this run had lost when the piece began) |
| 1.. | `{"event":"<type name>","t":<seconds since the session began>,"data":{...}}` |

A receiver must accept gaps in `index`: a piece pushed out by the limits, refused or dropped by a deny is never sent.

## Sending

`ITelemetryTransport` posts one piece at a time, oldest first, and is polled; a piece stays until its answer is final.

| Answer | From HTTP (`TelemetryPostResultForHttp`) | The piece |
|--------|------------------------------------------|-----------|
| `Sent` | 2xx | removed |
| `Retry` | 429, 5xx, no answer | stays; the next post waits, the delay doubles up to its bound |
| `Refused` | any other | removed and counted as dropped |

A retry posts the same bytes, and an answer can be lost after the receiver stored the piece. So **a receiver treats the same `(stream, index)` with the same bytes as success**, and other bytes under a stored address as a refusal.

## Limits

`TelemetryLimits` holds them. A piece is sealed when the next line does not fit; a line that does not fit an empty piece is dropped and counted. Over the total of the sealed pieces the oldest that is not being posted goes and its events are counted. A piece is also sealed by `Update` once its flush interval has passed. `Send` with warm buffers allocates nothing; sealing allocates.
