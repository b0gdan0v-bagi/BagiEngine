# The receiver of Telemetry

The contract of the service the channel posts to. The client side, the piece format and what a record holds: `CLAUDE.md`. `<url>` is the address an app is built with; every path below is under it.

## Posting

`POST <url>/<stream>/<index>`

- `<stream>` is 32 lower-case hex digits, `<index>` a decimal number without leading zeros. A stored name is built from the checked parts only.
- The body is what the `Content-Type` says, matched exactly:

| `Content-Type` | Body |
|----------------|------|
| `application/x-ndjson` | an event piece: UTF-8 JSON objects, one per line, each line ending in `\n`, the `start` line first, whose `stream` and `index` are those of the path |
| `application/octet-stream` | an attachment: any bytes |
| `application/json` | a deletion request: `{"install":"<32 hex>"}` and a `\n` |

| Answer | When | What the client does |
|--------|------|----------------------|
| 200 | stored, or the same bytes again | removes the piece |
| 409 | other bytes under a stored address | drops it |
| 400 | a bad path, `Content-Type` or body, or a `version` of the start line it does not know (this format is 1) | drops it |
| 411, 413 | no `Content-Length`; a body over 1 MiB, refused before it is read | drops it |
| 429 | too many posts; allow at least 600 an hour per address | posts the same bytes later |
| 507, any 5xx | the store is full or cannot write | posts the same bytes later |
| 401, 403, 404 | the access is refused, or nothing is there | posts the same bytes later |
| 3xx | never: a receiver does not redirect, and no client follows one | posts the same bytes later |

- A client can lose an answer and post again, also in a later run, so the same bytes under a stored address must be 200.
- A deletion request is never dropped: the client posts it until it gets a 2xx, and sends nothing else before that.
- `index` has gaps, a record can name an attachment that never comes and an attachment can have no record (`CLAUDE.md`, "The piece format"). None of this is an error.

## Access

- **A tester build of a desktop or a phone** sends `Authorization: Bearer <key>`, a key of its app that may `POST` and nothing else. It can be read out of the build, so it is no secret from whoever holds the build, and it must be easy to change.
- **A page** posts to its own origin with what the visitor already has there, the sign-in session or Basic; no key is built into a page.
- No CORS header. The `Content-Type` is matched exactly: none of the three is one a page of another origin can send without a preflight, so such a page cannot post with a visitor's session.

## Deletion

A deletion request removes every stream in which a `start` line names the install, the attachments of those streams too, and answers 200 also when there is none. The request itself need not be kept. A stream that holds attachments only cannot be attributed and goes with the retention.

## What is kept

- The bytes that were posted and their type, for 90 days, swept without a request.
- Nothing else: no address, user agent, account or e-mail, and the access log skips these paths.
- The privacy page of the site has to say what is kept, for how long and how to ask for deletion.

## Reading

For the tool of the makers. All three need a collect token as `Authorization: Bearer`; a sign-in session or a key that may post is not enough.

| Request | Answer |
|---------|--------|
| `GET <url>/` | `{"streams": [{"id": "<stream>", "pieces": [<index>, ...]}]}` |
| `GET <url>/<stream>/<index>` | the bytes, with the `Content-Type` they came with |
| `DELETE <url>/<stream>` | removes the stream |

An answer says its length (`Content-Length`, or chunked): the tool keeps no body that it cannot tell from a cut one.
