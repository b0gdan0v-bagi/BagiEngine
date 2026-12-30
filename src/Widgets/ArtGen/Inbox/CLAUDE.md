# Art inbox

The art that has arrived in a project, whoever made it: what the Generate panel's current run shows is only the last request of this editor. `ArtInbox` is plain data over the files, with no ImGui, session or control service. Editor only.

## An order

Every `.artgen.json` under `<app root>/artgen/out/` with a file of its stem beside it is a variant. An **order** is the variants of one preset and subject in one folder, so a folder of a CI archive or of the service holds several. Its id comes from those three alone and is stable over rescans, so it keys what the person did. A seed made twice keeps the newer file.

- **A set** (a folder with `manifest.json`) gives one order per job, read from the manifest: its folder is `<set>/<job>`, its pick is the chosen variant. A record and file found elsewhere with the same bytes of the record and size of the file are the same variant (a job of "My GPU machine" lies in `gpu-<id>/`) and are not listed again; the copy in `gpu-<id>/` says which file of which server order the set's variant is.
- **The source** is told by the folder (`gpu-`, `ci`), else by the record.
- A record can come from a server or an unzipped archive, so the scan is bounded (`ArtInbox.h`) and whatever does not read is left out.

## What the person did

`artgen/out/inbox.json` (`ArtInboxState`) holds per order: seen, `chosen`, `rejected`, `server` and the name of the last accept, plus the ids of server orders already fetched. It is read by the contract of `Widgets/EditorLayout/UserFile.h`, under `inbox.json.lock` when the file is there: moving a broken one aside must not meet another editor's write.

- **Seen is of variants** (`seenSeeds`): an order that gets a later one is new again, since its id stays. A mark with no seeds stays seen until the order is looked at again. The picked order of the panel is marked at once.
- **`chosen`** is a list, since the server may mark several files of one order; a Choose or an Accept here leaves exactly one. Absent is not empty: a row of a set then follows the manifest's pick, and an empty list takes that mark away while the manifest keeps the pick. A choice here overrides the pick (an accept from the inbox must not switch a live row); a pick made anywhere drops the override. A single number is a list of one.
- **`server`** is per seed the word the server was last known to hold. A variant whose word differs from it is not sent yet.
- **Several editors over one project.** A write is the changes not yet written, each one stored as an `ArtInboxStateChange`, made on the file as it is then, under `inbox.json.lock`, never the whole of memory. So a new change of the marks goes through `ArtInbox::Make`, must give the same when made twice and judges by the state it is handed.
- **A file that cannot be read or written now** keeps the changes in memory: the call answers an error, `GetNotice()` says why, `Update()` tries again, those of a project left are written to that project, and the inbox gets one last try when it goes. Until the file is read nothing says what is marked or fetched, so the server's reader asks for nothing.
- **A broken file moved aside and not written again** leaves memory as all there is of the marks: while there is no file, a write takes the whole of memory and a re-read keeps it. A file another editor writes meanwhile is the base again.

**The merge** with the server (`ArtInboxSync`), per variant of a server order (`gpu-<id>/`, by file name): a word said here since `server` wins, else one the server changed is taken, and it is sent to each file that holds another one. A model's files are the `.glb` and the pictures of its stem, which a web page may mark. What was sent is noted only once the server took it, and as it was sent. A word of the server goes into `inbox.json` alone, never into a set's manifest or the app.

## The server's orders

`ArtInboxServer` takes the done orders of the server of "My GPU machine" (`Gpu/CLAUDE.md`, "The server's API") that are not here into `artgen/out/gpu-<id>/`, so an order that finished while the editor was closed, or that another computer made with the same token, is in the inbox, and it exchanges the choices of the orders that are.

- **Beside the client**, with a transport of its own, one request at a time. The files of the order the client has open for the project (by id, or by key while its `POST` is unanswered) are the client's to take.
- **Whose order.** One of this project is taken by itself; another project's is listed as remote and taken only when asked (`get`), so one project's folder does not fill with another's art.
- **When.** The list is asked at the first tick with a project and a sign-in, on a refresh, when the panel opens, at each call for the sources (`../Sources/CLAUDE.md`, which shows how many of its orders are queued or running), and every `kArtInboxListInterval` while the panel says it is open.
- **Once.** An order taken or given up (gone, or no file of it usable) is noted in `inbox.json` by its id, so it is not asked for again, also after its files were deleted. One the client of the session ended done is noted the same.
- **Trouble.** No connection or a server error is tried again with the client's waits; a refused token stops every request until the next sign-in; a file that is not the promised one is asked again a few times and then left out, one that is gone at once. Each leaves a sentence (`notice`); a file is written only whole and checked, and is listed once its record is beside it.
- **Choices.** A queue of orders, each looked at (`GET /orders/{id}`), merged and, when a file differs, told by one `POST`, after the download in hand and the list; looks and new downloads take turns, so asking again and again starves neither. Only an order the list named done and the inbox holds. All of them are queued by the first list of a project and sign-in, by a refresh and when the panel opens; one by its download; the picked one when it is picked and with each list while the panel is open; `artgen_inbox {order}` queues its own; an order with a word to send when the inbox moves. Such an order the list did not name has the list asked once more.
- **A choice that does not arrive** stays pending: with no connection or a server error it is sent with the client's waits, also after a restart. A look or `POST` the server refuses (404, 409, 422) is left until a refresh or a sign-in and leaves a sentence.

## In the session

`ArtGenSession` holds the one inbox (`GetInbox()`) and reads `artgen/out/` at a change of the app root, after a run ended (seen at the next `GetInbox()`, since `Gpu/` also ends runs) and on request, so a steady frame reads nothing.

An accept takes the acceptors of the Generate panel (`AcceptInboxVariant`); what the request leaves out comes from the variant's record (`presetData`). A row of a set the session holds is written like a drop of the variant, by the set's frame. An order whose record names another project is accepted the same and says so (`madeFor`). A choice of a set's row is `PickVariant`, which tells the inbox; `rejected` and `none` stay in `inbox.json`, the manifest cannot drop a pick.

`ArtGenSession` also owns the server's reader (`EnableArtInboxServer`, `TickArtInbox`), which needs `EnableGpu` for the address signed in to.

## The panel

`config/panels/ArtInboxPanel.xml` over `ArtInboxPanelModel` (no ImGui) and the slot `artInboxVariants` (`ArtInboxPanelSlots`): Assets, Art Inbox (`view.artInbox`). Every action is an asset button with an `artInbox.*` command; the slot only picks a variant.

- The view is made again only when the inbox, the server's reader or the pick moved, so a steady frame builds nothing. Opening the panel reads `artgen/out/` again, since an archive can be put there by hand.
- Picking an order marks it seen and picks its chosen variant, else the first not rejected. Pictures are loaded only for the picked order and evicted with it, and loaded again when a scan finds a file of another size or time under a shown path.
- The model gives the server's reader its transport and ticks it on every frame, open or not; it is listed after the Generate panel in `WidgetsConfig.xml`, whose model installs the acceptors and the app root.
- A sound plays on the `Ui` bus, one at a time, and stops when the pick moves; the panel drops clips and pictures when it closes. A model turns in `ArtGenModelView`. The waveform drawing (`ArtInboxWaveform`) is the Generate panel's too.
- Accept writes the picked variant under the name field, which starts as the subject's (a set row: its job's); what the field does not say comes from the record, a sound takes the default processing into `assets/artgen/<name>.wav`. Replacing an app's clip is `artgen_accept`'s and the Generate panel's only.
- A test hands the model a session, and its own transport or none, so no case reads this computer's sign-in.
- The host offers it where it offers Generate.
