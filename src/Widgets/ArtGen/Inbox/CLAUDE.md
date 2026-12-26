# Art inbox

The art that has arrived in a project, whoever made it: what the Generate panel's current run shows is only the last request of this editor. `ArtInbox` is plain data over the files, with no ImGui, session or control service. Editor only.

## An order

Every `.artgen.json` under `<app root>/artgen/out/` with a file of its stem beside it is a variant. An **order** is the variants of one preset and subject in one folder, so a folder of a CI archive or of the service holds several. Its id comes from those three alone and is stable over rescans, so it keys what the person did. A seed made twice keeps the newer file.

- **A set** (a folder with `manifest.json`) gives one order per job, read from the manifest: its folder is `<set>/<job>`, its pick is the chosen variant. A record and file found elsewhere with the same bytes of the record and size of the file are the same variant (a job of "My GPU machine" lies in `gpu-<id>/`) and are not listed again.
- **The source** is told by the folder (`gpu-`, `ci`), else by the record.
- A record can come from a server or an unzipped archive, so the scan is bounded (`ArtInbox.h`) and whatever does not read is left out.

## What the person did

`artgen/out/inbox.json` (`ArtInboxState`) holds per order: seen, the chosen seed, the rejected seeds and the name of the last accept, plus the ids of server orders already fetched. The choice is kept on this computer only: the order API has no route for it. A row of a set keeps its pick in the manifest; a choice here overrides it (an accept from the inbox must not switch a live row).

## In the session

`ArtGenSession` holds the one inbox (`GetInbox()`) and reads `artgen/out/` at a change of the app root, after a run ended (seen at the next `GetInbox()`, since `Gpu/` also ends runs) and on request, so a steady frame reads nothing.

An accept takes the acceptors of the Generate panel (`AcceptInboxVariant`); what the request leaves out comes from the variant's record (`presetData`). A row of a set the session holds is written like a drop of the variant, by the set's frame. An order whose record names another project is accepted the same and says so (`madeFor`). A choice of a set's row is `PickVariant`; the manifest cannot drop a pick, so `none` takes back only what `inbox.json` holds.
