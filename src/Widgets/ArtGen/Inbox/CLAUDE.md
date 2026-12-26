# Art inbox

The art that has arrived in a project, whoever made it: what the Generate panel's current run shows is only the last request of this editor. `ArtInbox` is plain data over the files, with no ImGui, session or control service. Editor only.

## An order

Every `.artgen.json` under `<app root>/artgen/out/` with a file of its stem beside it is a variant. An **order** is the variants of one preset and subject in one folder, so a folder of a CI archive or of the service holds several. Its id comes from those three alone and is stable over rescans, so it keys what the person did. A seed made twice keeps the newer file.

- **A set** (a folder with `manifest.json`) gives one order per job, read from the manifest: its folder is `<set>/<job>`, its pick is the chosen variant. A record and file found elsewhere with the same bytes of the record and size of the file are the same variant (a job of "My GPU machine" lies in `gpu-<id>/`) and are not listed again.
- **The source** is told by the folder (`gpu-`, `ci`), else by the record.
- A record can come from a server or an unzipped archive, so the scan is bounded (`ArtInbox.h`) and whatever does not read is left out.

## What the person did

`artgen/out/inbox.json` (`ArtInboxState`) holds per order: seen, the chosen seed, the rejected seeds and the name of the last accept, plus the ids of server orders already fetched. The choice is kept on this computer only: the order API has no route for it. A row of a set keeps its pick in the manifest; a choice here overrides it (an accept from the inbox must not switch a live row).

## The server's orders

`ArtInboxServer` takes the done orders of the server of "My GPU machine" (`Gpu/CLAUDE.md`, "The server's API") that are not here into `artgen/out/gpu-<id>/`, so an order that finished while the editor was closed, or that another computer made with the same token, is in the inbox. It only reads: `GET /orders`, `GET /orders/{id}` and its files.

- **Beside the client**, with a transport of its own, one request at a time. The order the client has open for the project (by id, or by key while its `POST` is unanswered) is the client's and is left alone.
- **Whose order.** One of this project is taken by itself; another project's is listed as remote and taken only when asked (`get`), so one project's folder does not fill with another's art.
- **When.** The list is asked at the first tick with a project and a sign-in, on a refresh, and every `kArtInboxListInterval` while the panel says it is open.
- **Once.** An order taken or given up (gone, or no file of it usable) is noted in `inbox.json` by its id, so it is not asked for again, also after its files were deleted.
- **Trouble.** No connection or a server error is tried again with the client's waits; a refused token stops every request until the next sign-in; a file that is not the promised one is asked again a few times and then left out, one that is gone at once. Each leaves a sentence (`notice`); a file is written only whole and checked, and is listed once its record is beside it.
- **The rules of taking a file** (`ArtInboxFiles`) repeat what `ArtGenGpuClient` keeps to itself: a change of one is a change of both.
- **The choice** of such an order is kept here like any other: the API has no route for it.

## In the session

`ArtGenSession` holds the one inbox (`GetInbox()`) and reads `artgen/out/` at a change of the app root, after a run ended (seen at the next `GetInbox()`, since `Gpu/` also ends runs) and on request, so a steady frame reads nothing.

An accept takes the acceptors of the Generate panel (`AcceptInboxVariant`); what the request leaves out comes from the variant's record (`presetData`). A row of a set the session holds is written like a drop of the variant, by the set's frame. An order whose record names another project is accepted the same and says so (`madeFor`). A choice of a set's row is `PickVariant`; the manifest cannot drop a pick, so `none` takes back only what `inbox.json` holds.

`ArtGenSession` also owns the server's reader (`EnableArtInboxServer`, `TickArtInbox`), which needs `EnableGpu` for the address signed in to.

## The panel

`config/panels/ArtInboxPanel.xml` over `ArtInboxPanelModel` (no ImGui) and the slot `artInboxVariants` (`ArtInboxPanelSlots`): Assets, Art Inbox (`view.artInbox`). Every action is an asset button with an `artInbox.*` command; the slot only picks a variant.

- The view is made again only when the inbox, the server's reader or the pick moved, so a steady frame builds nothing. Opening the panel reads `artgen/out/` again, since an archive can be put there by hand.
- Picking an order marks it seen and picks its chosen variant, else the first not rejected. Pictures are loaded only for the picked order and evicted with it.
- The model gives the server's reader its transport and ticks it on every frame, open or not; it is listed after the Generate panel in `WidgetsConfig.xml`, whose model installs the acceptors and the app root.
- A sound plays on the `Ui` bus, one at a time, and stops when the pick moves; the panel drops clips and pictures when it closes. A model turns in `ArtGenModelView`. The waveform drawing (`ArtInboxWaveform`) is the Generate panel's too.
- Accept writes the picked variant under the name field, which starts as the subject's (a set row: its job's); what the field does not say comes from the record, a sound takes the default processing into `assets/artgen/<name>.wav`. Replacing an app's clip is `artgen_accept`'s and the Generate panel's only.
- A test hands the model a session, and its own transport or none, so no case reads this computer's sign-in.
- The host offers it where it offers Generate.
