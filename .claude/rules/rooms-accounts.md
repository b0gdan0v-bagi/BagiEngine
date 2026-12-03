---
paths:
  - "src/Modules/Rooms/**/*"
  - "src/Modules/RoomServer/**/*"
  - "src/Modules/RoomClient/**/*"
  - "tests/BECore/Rooms/**/*"
  - "tools/web/serve.py"
---

# Accounts in rooms: the ticket

A room server signs nobody in. The page that did (`tools/web/serve.py`) issues a short-lived **ticket**, the client shows it, and the room server verifies it alone with a secret both hold (`Rooms/RoomTicket.h`). No call goes between the two services, and the room server learns an opaque account id and nothing about the person.

This is the contract of both sides: change the page and the room server together.

## Ticket

`bt1.<P>.<M>`, at most 512 bytes.

| Part | Content |
|------|---------|
| `bt1` | the version; another form gets another prefix |
| `<P>` | base64url without padding of the compact JSON `{"a":"<account>","n":"<nonce>","x":<unix seconds>}`. A writer keeps this order; a reader takes any order and ignores unknown members |
| `<M>` | base64url without padding of HMAC-SHA256(secret, the ASCII text `bt1.<P>`) |

`account` and `nonce` are 32 lower-case hex characters, `x` an integer. There is no audience claim: a secret of its own per deployment is the boundary. One vector is pinned on both sides (`RoomTicketTest.cpp`, `tools/web/tests/test_ticket.py`).

## Account id

Made by the page only: the first 16 bytes, as hex, of HMAC-SHA256(`ACCOUNT_ID_SECRET`, `"bagi-account.v1\n" + provider + "\n" + subject`), `subject` the `sub` of the ID token. To the room server it is opaque: another issuer (anonymous accounts, another platform) may put its own 32-hex id into a ticket.

## Verification

In this order: the length; exactly three parts and the prefix `bt1`; the MAC, compared in constant time (no JSON of an unauthenticated text is parsed); the payload; `x <= now` is `ticket_expired`; `x > now + 600` is `bad_ticket`; a nonce already redeemed is `ticket_used`. Everything else wrong is `bad_ticket`. A nonce is **redeemed only when the create or join succeeded** (or when a record request that shows it is taken: `.claude/rules/rooms-records.md`), so a refusal such as `room_full` costs no ticket, and is kept until its `x`. At most 16384 unexpired redeemed nonces: a full set answers `rate_limited`, since a ticket that cannot be remembered cannot be admitted once.

The redeemed nonces live in memory: after a restart of the room server (or a wall clock set back past an expiry) a ticket can be shown again until it expires. One room server per secret, for the same reason.

## Protocol

The version stays `v` 1, every member is optional. `create_room` and a `join_room` by name take `ticket?` (a string of 1 to 512 bytes; another type or length is `bad_message`). A `join_room` by token ignores it: the member keeps its account. `joined` and a human seat of `lobby` get `account: true`, written only when true; a client reads an absent one as false and refuses another type. A message without accounts has the bytes it had before they existed. **The account id and the ticket are in no server message and no log line.** Error codes: `bad_ticket`, `ticket_expired`, `ticket_used`, `account_in_room`.

## Rules

- A server with no ticket secret ignores a ticket (the player is a guest), as an older server does.
- A server with a secret refuses the whole create or join on a bad ticket: no room, no member, no failed join counted. Admitting a guest instead would let a person play without an account unawares; a client may retry without a ticket.
- A `join_room` by name checks the ticket before it looks the code up, so a bad ticket is no oracle of which codes exist.
- `get_record` and `delete_account` take a ticket the same way, and a server that keeps records reads and writes them by the account id (`.claude/rules/rooms-records.md`).
- One account holds at most one seat of a room (`account_in_room`, no nonce redeemed): otherwise a rating is farmed against oneself. The same account may be in several rooms.

In code: `RoomHub::EnableAccounts` takes the verifier; the hub checks, adds the member and spends the ticket in one handler. The room keeps the id on the member for as long as it is one (`Room::AddMember`; a return by token keeps it, a leave frees it) and the lobby says only that the seat has one.

In the client: `RoomClient::Host` / `Join` take the ticket and `HasAccount()` answers (`RoomClient/CLAUDE.md`, "Accounts"). A browser game gets it with `RoomPageTicket` (`RoomClient/RoomPageTicket.h`): `Request()` right before each `Host` / `Join`, `Poll()` until it is no longer pending, then pass `GetTicket()`. A ticket is never kept for later, since it works once and not for long. No ticket (no sign-in, a guest of the page, no network, a build without a page) leaves it empty: the player joins as a guest, and a game that must not do that unawares says so first. Asking is a call of the game's and not part of `Host`, which stays synchronous. The browser request has **not run** in a browser against the page.

## Environment

| Variable | Who | Rule |
|----------|-----|------|
| `BAGI_ROOMS_TICKET_SECRET` | page and room server, the same value | 32 characters or more; environment only, never a flag, never printed. May be rotated: only outstanding tickets die |
| `ACCOUNT_ID_SECRET` | page only | 32 or more. **Never change it:** every account would become a new one. Separate from the ticket secret so that one stays rotatable |

Both services use the bytes of the variable as they are, nothing trimmed, or the same value would sign differently. The page takes both of its two or neither, only with sign-in, and refuses to start when they or its session secret are equal: the room server holds the ticket secret and must not be able to sign a session or trace an account id with it. Its route and answers: `tools/web/ACCESS.md`, "Tickets for online rooms".
