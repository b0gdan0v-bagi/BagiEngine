# The Gemini provider and paid providers

## Spend

Any paid provider (a session whose `estimate()` is not `None`) runs under `artgen_spend.py`, so it cannot spend past the limit of a run or of a day. A free one (ComfyUI, the plain fake) is not touched: no limit is read, no ledger, no `cost`.

**What a provider owes** (`artgen_generators.py`):

- `Session.estimate()`: the **most** one `run()` can cost, in USD. The limits hold only as far as it is an upper bound. `Generator.price(settings, pictures)`: the same for a preset's settings and reference pictures (without arguments: the default settings), without a network (the poll asks it).
- `Output.cost` (`amount`, `usage`, `estimated`). Without one, or with an amount that is not a number, the estimate is charged, `estimated: true`.
- A failed `run()` is charged at the estimate unless its `GenerationError` says otherwise: `billed=False` for a call that cannot have been billed (never sent, a refused connection, an HTTP refusal), `cost` when the answer said what it cost. A timeout or a broken answer after sending stays billed, and so does any other exception: an unknown outcome must not read as free.
- A paid `run()` gets no `cancel`, and nothing retries it: each call may be billed. A cancel takes effect after the file of the call in flight is written, before the next call. On the command line the first Ctrl+C of a paid run is such a cancel, the second abandons the call, also in a process started with SIGINT ignored (a shell's `&` job). It never charges less than what is known of the call: the estimate while it is in flight, its cost once the file is being written.

**Limits.** `spendLimitPerRun` and `spendLimitPerDay` (USD) of the git-ignored `tools/artgen/local.json`, defaults in `artgen_spend.py`. A request's `max_cost` (`--max-cost`, the bridge's `maxCost`) can only lower the run's limit. A file or value that cannot be understood refuses paid runs rather than falling back to a default.

**The ledger** `~/.bagi-artgen/spend.json` holds what was spent per local date, shared by every checkout of the machine. It changes only under `spend.json.lock` (`O_EXCL`; a stale one is taken over) and is replaced atomically. A missing file is nothing spent; one that cannot be read or written refuses paid runs and never counts as zero (a person repairs or removes it).

**A run.** After the status check and before anything is written or sent, `count` times the estimate must fit what is left of both limits. Each call then reserves its estimate under the lock and settles at the actual cost afterwards, so runs side by side cannot pass the day's limit together, and a process that dies leaves the estimate charged. A `regenerate` extra that no longer fits is not made (the run ends ok with a `budget` event); a base image that no longer fits (another run spent meanwhile) fails the run, keeping what was made.

**What is told.** `estimate` before the first call, `budget` for an extra left out, `spent` at the end however the run ends: the command line prints them (`--json`: as events); the bridge logs each and sends it to the editor in order with the other reports, as `artgen_spend_report {id, event, ...the event's other keys}` (one the editor refuses, an older build's, is logged and dropped), and reads the statuses again right after the end of a run that spent. The provenance of each file gets `cost: {currency, amount, estimated, usage}`; a failed call has no file, so only `spent` and the ledger count it. The poll's `providers[]` row of a paid provider has `price: {perImage}` and `spend: {today, perRun, perDay}` (`{error}` when limits or ledger cannot be read); a preset row of a paid generator has `price: {perImage}` at the preset's own settings and reference pictures.

## The provider

`../artgen_gemini.py` (`"provider": "gemini"`; starters `sprite_gemini`, `icon_gemini`). It makes pictures only, takes no negative prompt and no reference weight, has nothing to set up on the machine, and a seed reproduces nothing: it is not sent and only names the file. **The prompt, with the subject, and the reference pictures leave the machine for Google**, and every picture made carries Google's invisible SynthID watermark.

- **Preset.** `size` (default 1024x1024) is one the API makes (`model.json`: each aspect ratio at 1K, and twice that at 2K); another is refused with the nearest named, and nothing is rescaled. `negative` is refused: describe the scene positively. `params`: `background` (`transparent`, the default, or `opaque`), `keyColour` (`green`, the default; `magenta` for a green subject), `thinking` (the API's levels, the lowest by default).
- **Request.** The text, then the reference pictures in order. The text (`sent_prompt`) is the final prompt, the instruction of the reference's mode, and for a `transparent` one the instruction for a flat key background, so a preset's prompt asks for no background of its own.
- **References** (`tools/artgen/CLAUDE.md`, "Presets"): all three modes, and a `style` takes `moreImages`, so a set can follow its accepted sprites; the most in one request is the facts' (`input.maxPictures`). The API has no field for a mode or a strength: only words say what a picture is for (`MODE_INSTRUCTIONS`), so a `weight` is refused and a mode is a request the model may follow loosely. The key instruction comes last and says it replaces a picture's own background: a mode's words must not ask to keep one. The bytes of all pictures together stay within `input.maxInlineBytes`, refused before the status is asked.
- **Files.** Always a PNG: the answer's picture (JPEG or PNG by its bytes) is decoded, then cut out (`transparent`) or written as RGB (`opaque`, so the checks do not apply). The provenance adds `model` (the answer's), `models`, `sentPrompt` and `interaction`.
- **Failures.** An answer without a picture (blocked, failed, incomplete, text only) is a `GenerationError` with the status, the code and the model's text; a picture that cannot be decoded fails the run by name. Both are charged by the usage.
- **Cost.** `price_of` prices the answer's `usage` at the facts' prices. Usage it cannot price (missing, or no image tokens named though a picture came) charges the estimate, `estimated: true`. The estimate is the picture's price at its size plus allowances for the thinking level and per picture sent (`THINKING_ALLOWANCE_TOKENS`, `PICTURE_ALLOWANCE_TOKENS`). The allowances are **our guesses**, not bounds the API states: a bill above the estimate means raising them, or the limits do not hold.

## The API client

`../artgen_gemini_api.py` is the only code that talks to the service: `GeminiClient.create` (one interaction asking for one picture, back as an `Interaction`) and `GeminiClient.status`.

**The facts** (model, address, API revision, paths, sizes, prices, error codes) are data of `model.json`, with the day they were checked and the pages they come from. A fact is changed there, never as a literal in the code. To re-check: read those pages, compare, move `checked`, run the tests; then one paid generation by hand, since the fake API of the tests only repeats the documents.

**The key** is `GEMINI_API_KEY`, else `geminiApiKey` of the git-ignored `../local.json`, read at each use (`GOOGLE_API_KEY` is not read: a key meant for something else must not be spent). It goes into the `x-goog-api-key` header and nowhere else: never into `info()`, status details, provenance, an exception, a log or the poll. Answers are scrubbed of it before they are parsed, and the transport's exceptions are not chained.

**Transport.** Redirects are refused (the header would follow one). The address is `model.json`'s; the constructor argument is for tests and comes from no preset, environment or settings file; plain HTTP only to loopback. Answers are bounded in size. Nothing is retried.

**Billing.** Every failure is a `GeminiError`, a `GenerationError` whose `billed` is false only when the call cannot have been billed: no connection was made, or the answer is a 4xx / 5xx. A timeout, a lost or broken answer and a redirect count as billed. An answer with status 200 is an `Interaction` whatever its own `status` says.

**States.** No key: `no_key`, nothing is asked. A refused key: `no_key` with the API's message. Payment required, or a failed precondition whose message names billing: `billing`. Any 429: `quota`. Everything else (no connection, 5xx, a missing model, a refusal with no state of its own): `offline` with the message. The status is a free probe of the model with a short timeout, cached per key (a good answer for minutes, a bad one briefly). The probe cannot see quota or billing, so a `create` that meets one holds the state for about a minute, then it is probed again.

**Tests** never reach the service: `tests/conftest.py` removes the key variables, points the settings and the spend ledger at temporary files and fails any look-up of a Google API host, for the whole suite. `tests/fake_gemini.py` is the API on this machine.

## JPEG

The API's documented picture is a JPEG and the tools use the standard library only, so `../artgen_jpeg.py` decodes it: `decode(bytes)` gives a `Picture` (width, height, RGB bytes), a grey file included.

- **Read:** 8-bit Huffman, baseline, extended sequential and progressive, grey or YCbCr, sampling factors 1 and 2, restart markers. Everything else is refused by name (arithmetic coding, other precisions, lossless, hierarchical, CMYK, an RGB file, DNL).
- **Untrusted input:** damage that can be seen raises `JpegError`, never another exception. The size is bounded like a PNG's (`artgen_alpha.MAX_PIXELS`), the scans by a count, and a progressive file must refine each coefficient step by step, which also keeps its values in 16 bits. A cut file is refused, one without its end marker too (libjpeg would fill in grey). A changed byte inside the entropy data can still give a wrong picture: the format has no checksum.
- **Pixels are libjpeg's:** its accurate integer inverse DCT, "fancy" chroma upsampling and 16-bit colour conversion, so the tests compare with `djpeg` exactly (`tests/fixtures/jpeg/README.md`). A change that "improves" any of the three needs a tolerance there.
- **Speed:** the Huffman readers inline their bit buffer and a flat block skips the transform; keep both, pure Python has no room for a call per symbol.

## Cut-out

A generator without alpha is asked for a flat key background and `../artgen_cutout.py` removes it: `read_picture` (a JPEG, or an 8-bit RGB / RGBA PNG whose alpha is dropped), `cut_out(picture, key)` (the RGBA PNG; `KEYS`: `green`, `magenta` for green subjects), `encode_png` (also the opaque case).

- **Key.** A model never paints the colour asked for, so the background's is measured on the frame. Alpha ramps over the key's *dominance* (how far its channels stand above the others) between two fractions of the background's; every pixel counts, so holes are keyed. Without a frame mostly of the key's hue nothing is keyed and the result is opaque: the checks fail it and `regenerate` can act.
- **Colour.** Clear pixels are black (Accept's downscale premultiplies alpha, and no key colour is left to bleed). Edge pixels are unmixed from the background and lose the key's dominance. That is not enough where the object is far from the key: a pixel that is part background keeps no dominance there and shows as an olive or teal rim. So an edge pixel that reads as a mix of the nearby clean object colour and the background takes that colour; a colour of its own (an outline) stays. Interior colours are not touched.
- **Limits.** The ramp knows only the background, so against a colour far from the key the edge comes out up to half a pixel wider and harder. An outline of a pixel or two may take the fill's colour on its soft rim. A subject with parts of the key's hue becomes see-through there: use the other key. A shadow or gradient painted on the background stays as a haze the `halo` check sees.
- A change of a threshold or of the edge's colour needs a look at a picture, not only the tests: they pin the verdict, the dominance and the colour of flat shapes.
