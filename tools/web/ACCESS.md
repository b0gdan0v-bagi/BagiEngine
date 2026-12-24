# Who may open a web build: open, Basic, or sign-in

`serve.py` has three doors, chosen by the variables of the service; the start line says which one is on (never a secret, a token or an email).

| Door | Variables | What a visitor sees |
|------|-----------|---------------------|
| Open | none | the app |
| Basic | `BASIC_AUTH_USER`, `BASIC_AUTH_PASSWORD` | the browser's password box (`CLAUDE.md`, "The headers of `serve.py`") |
| Sign-in | `PUBLIC_URL`, `SESSION_SECRET`, the client of one provider or more, optional `SIGNIN_ALLOW`, `SIGNIN_GUESTS`, `SESSION_DAYS` | `/signin`: a button per provider, and "Play without signing in" unless `SIGNIN_GUESTS=0` or `SIGNIN_ALLOW` is set |

Basic and sign-in exclude each other (the server does not start with both). Without `SIGNIN_ALLOW` sign-in is **identity, not a closed door**: any account of a configured provider comes in, and so does a guest; its purpose is that a match a signed-in visitor sends carries who sent it. With `SIGNIN_ALLOW` it is a closed door (below).

**An editor page** (`"editor": true` in the package's `manifest.json`; a `*.editor` marker in the folder or a `manifest.json` that cannot be read counts too) is published only behind a closed door: Basic, or sign-in **with** `SIGNIN_ALLOW`. `serve.py` does not start it otherwise, unless `--host` is a loopback address and no `RAILWAY_*` marker is set, and `build_and_deploy.py --deploy` refuses the service first (`DEPLOY.md`, "The editor page"). Whoever passes the door can change everything the page can.

## Sign-in

- **Providers.** `PROVIDERS` in `serve.py` is the table of the providers a deployment can turn on; one is on when both of its variables are set (Google: `GOOGLE_CLIENT_ID`, `GOOGLE_CLIENT_SECRET`). An OpenID Connect provider is one row (its authorization and token endpoints, its issuers); one that is not (plain OAuth with a profile call) is a `Provider` subclass with `authorize_url` and `identity`. The routes carry the provider id: `/auth/<id>/start`, `/auth/<id>/callback`.
- **The flow** is the authorization-code flow with the client secret on the server: `/auth/<id>/start` sends the visitor to the provider with a random `state` and `nonce` (kept in a signed cookie `bagi_signin`, path `/auth/<id>/`, 10 minutes); `/auth/<id>/callback` checks `state`, exchanges the code at the token endpoint, and checks the ID token's issuer, audience (and `azp` when there are several), expiry, `nonce`, `sub` (the provider's number of the account: 1 to 255 ASCII characters) and `email_verified`. The signature of the ID token is not checked: it comes straight from the token endpoint over TLS, which OpenID Connect Core 3.1.3.7 (6) allows, and it keeps `serve.py` standard library only (no RSA). Why not the Google button script: a third-party script in a cross-origin isolated page needs CORP headers Google does not promise, and a popup fights `Cross-Origin-Opener-Policy: same-origin`; the code flow is two top-level redirects and works with the isolation headers on every answer.
- **The session** is a cookie `bagi_session` signed with `SESSION_SECRET` (HMAC-SHA256): `{"p": provider or "guest", "e": email, "s": the ID token's `sub`, "x": expiry}` (a guest's has no `e` and no `s`), `HttpOnly`, `SameSite=Lax`, `Secure` when `PUBLIC_URL` is https, `SESSION_DAYS` long (default 30). Nothing is stored on the server, so a new `SESSION_SECRET` ends every session at once (the way to throw everybody out). `/auth/signout` clears it; `/signin` with a session shows the account and the sign-out.
- **Without a session** a page (`/`, `*.html`) answers 303 to `/signin` and anything else 401 (no Basic challenge); `/healthz` stays open. The isolation headers are on every answer, the sign-in page included (it has no script and no resource of another origin; its `Content-Security-Policy` says so).
- **Limits:** 30 sign-in requests (start, callback, guest) an hour per client address (the address rule of the match store, `MATCH_FORWARDED_FOR`). The access log skips every `/auth/` line (code, state) and every `/matches/` line.

## The allowlist (`SIGNIN_ALLOW`)

For a page that only chosen people may open (a studio editor build): `SIGNIN_ALLOW=a@example.com,b@example.com` (commas, semicolons or white space; case does not matter; an entry that is no email stops the start).

- **After the provider's token.** The callback checks the verified email of the ID token against the list; another account gets a plain 403 page and **no session** (the page does not name the email). Guests are off whenever the list is set (`SIGNIN_GUESTS` is ignored, `/auth/guest` is 404, a guest cookie opens nothing).
- **On every request.** The list is checked each time a session is read, not only at sign-in, so an email taken off the list (variable changed, service redeployed) loses the page, the files and the match posts at its next request, not when its cookie expires. The start line says `allowlist on`, never the emails.
- **Every service keeps its own access.** The session cookie is host-only (no `Domain` attribute) and signed with that service's own `SESSION_SECRET`. A studio service never shares its secret, and no cookie goes on the parent domain: one secret or one domain cookie for several services would make the access of one the access of all. A cookie of another service fails the signature. One sign-in over several pages is the later entry `web-signin-hub-tickets`.

## Tickets for online rooms

A room server signs nobody in; the page tells it who a player is with a short-lived ticket. The form of a ticket and of an account id, and how the room server judges one, are `.claude/rules/rooms-accounts.md`.

- **On** with `BAGI_ROOMS_TICKET_SECRET` and `ACCOUNT_ID_SECRET`, off with neither (`/ticket` is then a path like any other). The server does not start with one of them only, with one shorter than 32 characters, without sign-in, or with two of the three secrets (these and `SESSION_SECRET`) equal; the message holds no value. The start line says `tickets on` or `tickets off`. Both values are taken byte for byte: no space or newline is trimmed.
- **`BAGI_ROOMS_TICKET_SECRET`** signs the tickets and is set to the same value on the room server. It may be rotated on both services together: only the tickets still outstanding die.
- **`ACCOUNT_ID_SECRET`** makes the account id from the provider and the `sub`, and stays on the page. **Never change or lose it:** every account would become a new one.
- **`GET /ticket`** answers 200 `{"ticket": ..., "expires": <unix seconds>}` (`no-store`): a new single-use ticket, good for 120 seconds, so the app asks right before it hosts or joins. 401 without a session; 403 for a guest; 401 `sign in again` for a session made before the cookie kept the `sub` (it stays signed in, and gets tickets after the next sign-in); 429 with `Retry-After` above 120 tickets an hour for one account. There is no CORS header: only a page of this origin can read the answer. No ticket, account id, `sub` or email is logged.
- Whoever the door lets in with an account gets tickets, so with `SIGNIN_ALLOW` only the listed ones do.

## What a room server keeps

A room server with a database (`tools/rooms/README.md`, "Records of players") keeps, for a game that has a record rule:

| Table | Holds |
|-------|-------|
| `bagi_room_records` | one row per game and account id: the record (`data`, the game's JSON, such as a rating and counts; `number`, which the others in a room see) and the time of its last change. No name, no email, no address |
| `bagi_room_matches` | the random id of every match already counted, its game and the time. No account id |
| `bagi_room_schema` | the version of the tables |

An account id is also in the server's memory while its room lives or a write about it waits. No log line of the server holds an account id, a ticket or a record.

**Deletion from the app** is the player's own: `delete_account` with a fresh ticket removes the account's records of every game of that database (a game has to offer it).

**Deletion on a request by mail.** Neither service keeps a table from emails to account ids, so the person has to bring theirs: they sign in to the page, open `https://<page domain>/ticket` and send the answer. The `a` in the payload of its `ticket` is the account id; the ticket has expired long before the mail is read, so it lets nobody in. What came by mail is typed at the prompt, never into a command line, and only an id of the right form comes out:

```bash
python3 -c 'import base64, json, re; a = json.loads(base64.urlsafe_b64decode(input("ticket: ").strip().split(".")[1] + "=="))["a"]; print(a if re.fullmatch("[0-9a-f]{32}", a) else "not an account id")'
```

Then either run the server's executable with the database's variable set, `BAGI_ROOMS_DATABASE=<url> <room server> --delete-account <32 hex>` (in a running container: `/app/room-server --delete-account <32 hex>`), or delete the rows in SQL, `DELETE FROM bagi_room_records WHERE account = '<32 hex>';`. Both leave no mark of the deletion, so **a match that is running at that moment may write a record again**: repeat it after the match. A person who cannot get a ticket any more (taken off `SIGNIN_ALLOW`, the account at the provider gone) cannot be matched to a row.

## The privacy page

`GET /privacy` is open behind every door (no session, no password): the OAuth consent screen of a provider must link a privacy policy before the app can be published, and the provider checks the link. It says, in both languages, what the server keeps (the email and the provider's account number in the session cookie, the email with the matches a visitor agreed to send, nothing about a guest, 90 days at most, used only for the computer players, shared with nobody), that online play gets an opaque id made from that number through a ticket and that the room server never gets the email, that a room server may keep a record under that id ("What a room server keeps": no name or email, one public number, until deleted, backups until they expire, match ids without an id of anybody), and whom to write to: `PRIVACY_CONTACT` (an email address), else "the operator of this service". `/signin` links it, and `GET /terms` (open the same way: a free game in testing, no warranty, play fairly) links back. The text is in `serve.py` (`PRIVACY_TEXT`): change it there when the page or a room server starts keeping anything else, or keeps it otherwise.

## Matches with sign-in

- **The stamp.** The first piece a signed-in visitor posts to a match writes `<store>/<id>/tester.json` = `{"provider", "email"}` before the piece; a later piece from another account (or a guest) is **403**, so nobody can add to someone else's match. A guest's match has no stamp. `GET /matches/` lists `"tester"` for a stamped match. The email comes from the provider's checked token, never from the page.
- **Collecting.** A session never lists, reads or deletes matches (every Google account can have one). `GET` / `DELETE /matches/...` need `Authorization: Bearer <MATCH_COLLECT_TOKEN>` (a service variable, 32 characters or more); without the token nobody can collect and the start line warns. The token also works beside Basic.

## Local tests

`SIGNIN_FAKE_EMAIL=me@example.com serve.py --root dist --host 127.0.0.1` adds a provider `fake` that signs in as that address without any network (`PUBLIC_URL` and `SESSION_SECRET` default to the local address and a random secret). It is refused unless `--host` is a loopback address and no `RAILWAY_*` marker is in the environment, so the Docker image (which listens on `0.0.0.0`) cannot turn it on.

## The owner's checklist (Google, once)

1. [Google Cloud console](https://console.cloud.google.com/): a project; **APIs & Services → OAuth consent screen**: External, app name, support email, scopes `openid` and `email` only; **Branding**: home page `https://<service domain>/`, privacy policy `https://<service domain>/privacy`, terms of service `https://<service domain>/terms`, authorized domain `<service domain>` (publishing refuses without them).
2. **Publish the app** (consent screen → Publish app). In "Testing" only the listed test users (at most 100) can sign in; `openid email` are not sensitive scopes, so publishing needs no verification review.
3. **Credentials → Create credentials → OAuth client ID**, type Web application, **Authorized redirect URI** `https://<service domain>/auth/google/callback` exactly (no JavaScript origin is needed). Copy the client id and the secret.
4. `railway variables --service <name> --set GOOGLE_CLIENT_ID=... --set GOOGLE_CLIENT_SECRET=... --set PUBLIC_URL=https://<service domain> --set SESSION_SECRET=<python -c "import secrets; print(secrets.token_urlsafe(48))"> --set MATCH_COLLECT_TOKEN=<another one> --set PRIVACY_CONTACT=<your email>`; remove `BASIC_AUTH_USER` and `BASIC_AUTH_PASSWORD` (`railway variables --service <name> --remove ...` or the dashboard); redeploy.
5. Check: the start line says `access: sign-in with google or as a guest (https://...)`; a private window lands on `/signin`; sign in, play, then `curl -H "Authorization: Bearer $MATCH_COLLECT_TOKEN" https://<domain>/matches/` lists the match with your email.
6. Online play with accounts: make two different values with `python -c "import secrets; print(secrets.token_urlsafe(48))"`; `railway variables --service <page> --set BAGI_ROOMS_TICKET_SECRET=<first> --set ACCOUNT_ID_SECRET=<second>`, `railway variables --service <room server> --set BAGI_ROOMS_TICKET_SECRET=<first>`, redeploy both and keep a copy of the second ("Tickets for online rooms"). Check: the start line of the page says `tickets on`, and `/ticket` answers a signed-in browser with a ticket. A game that keeps records also needs a database on its room server (`tools/rooms/README.md`, "Records of players"); read `/privacy` before that deploy.

Another provider later: its client in its own console with the redirect `https://<domain>/auth/<id>/callback`, its two variables, redeploy.
