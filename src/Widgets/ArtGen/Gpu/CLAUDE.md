# My GPU machine

The editor's way to order art from the owner's machine with ComfyUI through a server on the net, with no Python and no service on this computer. The editor orders an order text (`tools/artgen/ci/order/CLAUDE.md`), a server runs it, the editor takes the files back. Editor only.

## The server's API

This is the contract of a server; the one that implements it is the generation service of the machine with the GPU (`tools/artgen/server/CLAUDE.md`). Base `<url>/api/art/v1`, `Authorization: Bearer <token>`, JSON; a refusal is `{"detail": "..."}`.

| Request | Answer |
|---|---|
| `GET /status` | `{"machine": {"state": "online" or "busy" or "offline", "note"}, "presets": [names]}` |
| `POST /orders` `{"app", "count", "key", "order": "artgen-order: 1\n{...}\n", "preset"}` | `{"id"}`; the same `key` again answers the same id, so a lost answer is safe. 401/403 token, 422 order refused, 409/429 refused |
| `GET /orders` | `{"orders": [{"id", "key", "app", "state", "preset", "subject", "created"}]}`, the kept ones the token sees |
| `GET /orders/{id}` | `{"id", "state": "queued" or "running" or "done" or "failed" or "canceled", "preset", "subject", "created", "ahead"?, "percent"?, "note"?, "files": [{"n", "artifact", "name", "size", "sha256", "provenance", "choice"?}]}`; `files` when done |
| `GET /orders/{id}/files/{n}` | 200 with the bytes, never a redirect; 410 when they are gone |
| `POST /orders/{id}/cancel` `{}` | `{}` |
| `POST /orders/{id}/choice` `{"files": {"<n>": "chosen" or "rejected" or "none"}}` | `{}`. Only the named files change, all or none of them; `none` clears. 404 unknown order or `n`, 409 the order is not `done`, 422 a bad body or word |

- A token is of one of two kinds. **order:** every request, and only the orders of the token's **name** (a token issued again under one name sees them; another name's order is a 404). **choose:** status, list, look, files and choice of **every** order; `POST /orders` and cancel are a 403.
- `created` is ISO 8601 with its offset (UTC). `choice` is `chosen` or `rejected`, absent while undecided; the Art Inbox reads and writes it (`Inbox/CLAUDE.md`), the client ignores it, as it does `preset`, `subject` and `created`.

- An `id` is 1 to 64 of `A-Z a-z 0-9 _ -`. `artifact` is `art` or `models`; `name` is a plain file name; `sha256` is hex of the file's bytes; `provenance` is the file's `.artgen.json` record as an object.
- What any server owes the client behind the API: it runs `order` as the job `generate` of the engine's pipeline `artgen` does (`tools/artgen/ci/CLAUDE.md`, "The engine's pipeline"), with no gate `pick` and no `pack`; it takes `app` and `count` as that job's params; it lists pictures and sounds as the artifact `art` and models as `models`; it serves the files' bytes itself; and it issues and revokes tokens that can do only this.

## Reading an answer

`ArtGenGpuWire` writes each request body and reads each answer. Every text of an answer is a stranger's.

- An unknown key is ignored; a missing or mistyped optional one is its default. A body that is no JSON object is an error sentence that quotes nothing of it, so an HTML page of a proxy is never shown. A refusal's `detail` is shown as one line.
- **An order state this build does not know is still waiting**; an unknown machine state forbids nothing.
- **Caps** (`kMaxArtGenGpu*`): presets, rows of the list, files and their size; a text is cut at a character boundary. An id is never cut. A `provenance` over its cap is left out and its file kept.
- **A file row is refused** (counted, one warning) for a `name` that is absolute, holds `..`, a separator or a drive, starts or ends with a dot or a space, is a Windows device or has a character beyond ASCII letters, digits and `_ - . ( ) +` and space; a bad `sha256`, `size` or `n`; a second row of one `n` or one name in any case.

## The order

`WriteArtGenOrder` (`ArtGenOrderWriter`) writes, of a project, the text `artgen.py order` writes of it: `tools/artgen/tests/fixtures/order_cpp/` holds one that the tests of both writers reproduce byte for byte. A change of the format or of what an order carries goes into `artgen_order.py`, `artgen_order_write.py` and here.

- **What an order carries leaves this computer.** Every file of the project (preset, workflow, picture) is followed through its links, and one that leads out of the project is not read.
- The run's own reference (the panel's) replaces that of every preset of the order, so an engine starter is carried with it; a picture named by an absolute path inside the project is renamed from its folder.
- It refuses what would send a wrong file or what the form can put right; node types, sizes and params are the server's to judge.
- **A model may be ordered from a picture** (`reference` of the mode `source`, the run's or the preset's own): it travels in `files` like any reference picture. The mode goes to model presets alone and every other mode to image presets alone, refused here so that no picture leaves for a server that would refuse it. A workflow the engine maps to the mode stays behind, a project's own travels.
- **Two limits.** A text is held to `kMaxArtGenOrderBytes`, the CI's, but with a `source` reference to `kMaxArtGenSourceOrderBytes`, the server's: a picture shrunk to the CI's limit makes a poor model, and such an order never travels through an entry.
- A text over its limit has its pictures halved as the Python writer halves them (`ArtGenOrderPictures`). The PNG writer is its own (`ArtGenOrderPng`): the linked one writes RGBA only, and a grey or an opaque picture must lose the channels it does not use. The shrunk bytes are not the Python writer's.
- **A shrink costs little more than the size that fits**, since it runs on the main thread. A halving works on the pixels of the last one, and the PNG writer gives up a size once a lower bound of its output (the entropy of the tokens so far and their extra bits) is past what one picture may take of the order; the smallest side is always written, so a refusal lists real sizes. The session's `ArtGenOrderPictureCache` remembers by path, time and size what each halving gave, so the jobs of a set decode and encode a reference once. Neither changes the order's text.

## The sign-in

`artgen-gpu-login.json` of the editor's user folder (`ArtGenGpuLogin`) holds `url` and `token`; no address is written in the code. It is private: one others can read is refused, not used. The address rule is the Todo tab's (`https`, or `http` to this machine, no path, no IPv6 literal; any name the system resolves and any port), and the token is a `TodoSecret`, which formats as `<token>`: only a request reveals it, and no log line or sentence holds it.

## The transport

`IArtGenGpuTransport` sends one request at a time off the main thread, is polled by its owner and wakes the main loop when a reply waits; a reply is told apart by its tag. A request of a file has a longer limit and deadline than one of JSON. A build without sockets answers Offline. Tests give the code `FakeArtGenGpuServer` (`tests/Common/`) as its transport.

## The client

`ArtGenGpuClient` drives one order, that of the current project, moved by `Tick()` with the caller's clock: status, `POST`, a look every few seconds while the order is open, its files. Main thread only. How a reply is read, and the wait after one that did not work, is `ArtGenGpuReplyRules`, shared with the inbox.

- **One order per project at a time, never sent twice.** It is kept with its `key` before anything leaves, so a lost answer, a restart or a crash sends the same key again, and with its id after the answer. An order made on another address than the one signed in to waits: its id means nothing there. Nothing leaves that the file has not taken first: an order that cannot be kept is refused, and the `POST` waits for the word that it may have left.
- **A trouble keeps the order.** No connection, a 5xx, a redirect or an answer that does not parse is tried again, less and less often; 401 and 403 stop every request until the next `SetLogin`. It ends only by the server's word: a state, a refusal (the `POST`'s 429 is one), 404 or 410 of the order, 404 of `/status` before it left.
- **Cancel** of an order that never left, or of a done one whose files are coming, is local. Else the server is asked, and a second cancel while it cannot be reached ends the order here, so a dead server never blocks the next one.
- **Files** go to `<project>/artgen/out/gpu-<id>/`, each with `<name>.artgen.json`, and only when size and `sha256` are the promised ones; one already there with those bytes is not asked for. A run that made `.glb` models gives only those (the pictures show them). A file of no known kind or with no `seed` in its provenance, gone, or wrong `kArtGenGpuFileAttempts` times is left out; an order with none left has failed.
- **The rules of taking a file** (what it is by its name, what of a done order is taken, when it is there already, what is written beside it) are `ArtGenGpuFiles`, used by the client and by the Art Inbox (`Inbox/CLAUDE.md`, "The server's orders"), so an order looks the same whichever brought it.
- **`artgen-gpu-orders.json`** of the editor's user folder (`ArtGenGpuOrders`) holds, per project root, the open order and the last ended one, with the caller's own `context` and the taken files by name and seed. A save rewrites one project's row only, so editors of two projects do not lose each other's. It is read by the contract of `Widgets/EditorLayout/UserFile.h`; a row that cannot be read is copied to a `.bad` name first.
- **A file that cannot be read now holds, for all the client knows, an open order:** `Submit` is refused and `Tick` reads it again; the order found then is the run or the job again, as at a restart, and the inbox's reader takes nothing from the list meanwhile. A change the file refused is saved again later, also after a switch of the project, and once more when the client goes.

## In the session

`ArtGenSession` owns the client from `EnableGpu` on (the panel's model enables it for the editor's own session); `ArtGenGpuRun` holds the sign-in, the client and the order and knows no session, and `ArtGenSessionGpu.cpp` is the session's part.

- **The provider row `gpu`** is listed with and without a service and is ready once signed in, until the token is refused or the server takes no orders. A machine that is off does not unready it: orders wait.
- **The target** a request does not name is the person's choice, else the service where the editor can run one, else the machine. The choice is kept in `artgen-target.json` of the editor's user folder; a kept service is no choice for an editor with no bridge.
- **A run is one order**: what cannot be ordered is refused at the request (a set's job fails with the sentence and the queue goes on), and `Cancel` is the client's.
- **The order's context** holds what makes the run again, so a restart or a switch of the app root shows the open order as its run or set job and sends nothing twice.
- **Files** of a set's job are copied from the order's folder into the job's, under the service's names, so a set looks the same whoever made it. A single run's stay in the order's folder.

## With no service

While no service is connected the form lists what `ArtGenGpuCatalog` reads: the project's `artgen/presets/` and `artgen/workflows/`, and the engine's in `tools/artgen/` of a content root, which a package of the editor carries too (`tools/export/CLAUDE.md`). A service's report replaces the lists, and the files are read again once it is gone, after a Save and on a switch of the app root. Only `comfyui` presets are listed, a combo input has no choices (ComfyUI alone knows them), and the catalog checks a preset's shape and its workflow only: the rest is the run's to refuse.
