# The Generation Service

## Overview

The service of the machine with the GPU: it serves the order API of the editor's "My GPU machine" (`src/Widgets/ArtGen/Gpu/CLAUDE.md`, "The server's API" is the contract) and runs each order as the job `generate` of the engine's pipeline. Standard library only; it needs an engine checkout, ComfyUI and, for 3D models, Blender. The scripts lie in `tools/artgen/`.

| File | Purpose |
|------|---------|
| `artgen_server.py` | The command line: `token`, `serve`, `autostart` |
| `artgen_server_http.py` | The requests, who they answer, the machine's state |
| `artgen_server_tokens.py` | The token file |
| `artgen_server_orders.py` | What an order must be, its folder, the files that are served |
| `artgen_server_run.py` | The queue and the child that runs an order |
| `artgen_server_autostart.py` | The start at the Windows logon and the log of a service without a console |

## Running it

```bash
python tools/artgen/artgen_server.py token issue --name mac     # prints the token once; --kind choose for a page that only chooses
python tools/artgen/artgen_server.py token list                 # ids, names and kinds, no secrets
python tools/artgen/artgen_server.py token revoke ID            # holds from the next request
python tools/artgen/artgen_server.py serve                      # --help: the port, --url, --blender, --generator, --keep-days, --origin
```

The data folder (`--data`, taken by every command; default `~/.bagi-artgen-server`) holds `tokens.json` and `orders/<id>/`: the record, the order's text and a folder `run-<k>/` per attempt with its log and files. One service per data folder: a second one is refused. On POSIX only its owner opens the folder: the service sets that at every start, also on a folder it did not make.

**Loopback only.** There is no `--host`. Another computer reaches the service through an https front of your own private network on this machine, for example `tailscale serve --bg 8791` (the port of `serve`): the editor takes `https`, or `http` to its own machine only.

## Setup on Windows

In this order, from the engine's checkout, as the Windows user who will stay logged on:

1. `python tools/artgen/artgen_setup.py install` (`--audio` for sounds, `--model` for 3D; `comfyui/CLAUDE.md`, "Setup").
2. For 3D models, install Blender; `serve --blender PATH` when it is not found by itself.
3. `python tools/artgen/artgen_server.py token issue --name mac`, and give the person the token.
4. `python tools/artgen/artgen_server.py autostart install` with the flags of `serve`, then `autostart status`. It starts at the next logon; `serve` starts it now.
5. The https front of the private network (`tailscale serve --bg 8791`).

- `autostart install` writes the value `BagiArtServer` of the user's `Run` key: `pythonw.exe` of the Python that ran the command, the script by its absolute path and the flags, `--data` and `--blender` made absolute. A second `install` replaces it; a moved checkout or Python needs one.
- Windows takes a short command line there, so a longer one is refused: use shorter paths.
- It is a start **at logon, not at boot**: after a reboot with nobody signed in nothing serves.
- With no console the output goes to `<data>/server.log`, started anew past a size limit. `autostart remove` ends the next starts only; a running service is ended in Task Manager (`pythonw.exe`), and an order it ran is queued once more.

## Orders

- One order runs at a time, the oldest first, as a child `ci_generate.py --any-app`: a crash stays in the child, and an updated checkout serves the next order.
- The GPU is shared with the CI through the lock of `tools/artgen/ci/CLAUDE.md`: an order waits for a CI job and says so in its note. ComfyUI is started and stopped per order; one started by hand is left.
- **Restart:** an order the service did not see end is queued once more, then fails, so a reboot loses nothing and a crashing order does not loop. A stop of the service counts as that.
- **Choice:** what a person says of a file (`chosen`, `rejected`, or neither) is kept in the order's record and goes with the order. Several files may be chosen.
- **Retention:** a finished order is removed with its files `--keep-days` after it ended. The number of open orders is limited, so a looping client cannot fill the disk.
- An order is data from outside: it is checked as its run will check it before anything is written, and a file is served by its number through the path the service stored.

## Tokens

- A token has a **name**, and the orders belong to the name: a token issued again under it still sees them.
- A token has a **kind** (the contract's "two kinds"): `order` is the editor's; `choose` is for a phone or a page that picks among the results and must not be able to spend the GPU. An `order` token finds another name's order as unknown as one that never was.
- The file holds a SHA-256, never a token. Mode 0600, written atomically, one writer at a time, read at every request. A file that cannot be read or does not parse denies everyone and is not written over.

## What a request goes through

The token is checked first, before the route is looked for and before the body is read (401). A `POST` needs one `Content-Length` under the cap and no chunked body; a socket has a timeout; a connection carries one request. There is no route but the contract's, and nothing of a request's path reaches the file system. `GET /status` says `busy` while any art job holds the GPU and `offline` when a run could not get a ComfyUI.

**A web page on another address** needs `serve --origin URL` (repeatable, none by default): its browser then gets the CORS headers and an answer to the preflight. No request is refused for its `Origin`: the token is the guard, and no cookie is read.

**Never logged:** a token, a header, a body or anything else of a request. The log of a run, in the order's folder, is the job's own output and goes with the order.

## Tests

`.venv/bin/python -m pytest tools/artgen/tests/test_artgen_server_*.py`: the store, the queue over the fake generator, the API over real sockets on a free loopback port, and the autostart over a stand-in registry.
