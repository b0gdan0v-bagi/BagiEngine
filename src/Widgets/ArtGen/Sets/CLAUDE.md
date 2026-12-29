# Art generation sets

## Overview

A **set** is one preset applied to a list of subjects: one **job** per subject, all with the same first seed so the style matches. The model (`ArtGenSet`) is plain data over the manifest, with no ImGui, session or control service; the session's part is `ArtGenSessionSets.cpp` (the queue and the life of a job) and `ArtGenSessionSetAccept.cpp` (pick, Accept all, Keep). Editor only.

## Names and subjects

A set and a job name pass `IsValidSpriteName`: the set name is a folder, the job name a folder, the file stem and the sprite, clip or model name of Accept all, so job names are unique in a set, without letter case (`IsSameArtGenName`; a manifest that holds such a pair is not read). Names and timestamps are UTC, so sorting the text sorts the time.

## Job states

A set is **active** while a job is `Pending` or `Running` (`IsActive`); a failed or cancelled job never stops it. A `Done` job may have a **pick**, the seed of one of its variants.

**`more`** marks a `Done` job queued again for extra variants; variants, pick and `accepted` are untouched. Every end of a job goes through `EndArtGenJob`: a more-run that fails or is cancelled (an editor closed in the middle too) leaves the job **`Done`** with the reason in `error` as a note, because Retry of a failed row would drop its variants, pick and accepted.

## The manifest

`<app root>/artgen/out/<set>/manifest.json`, format `kArtGenManifestFormat`. Only `WriteManifest` writes it, at every change of a job (keys in byte order, the draft's text as it is); `ReadArtGenSet` reads it.

```
{"manifest": 1, "set", "created", "kind" ("image"|"audio"|"model"), "preset", "presetData" (a draft's content, else null),
 "count", "seed" (the first seed of every job), "processing" (an image set: null | {"settings", "frame"}),
 "reference" (null | {"mode", "image", "moreImages"?, "weight"?}), "atlas" (null | a group name),
 "jobs": [{"name", "subject", "state", "error", "variants": [{"seed", "file", "provenance", "kind"}],
           "pick": seed|null, "accepted": null | {"as", "date", "kept"}, "more": null | {"seed", "count" (1..16)}}],
 "target"? ("gpu")}
```

- `processing` is the frame of an image set (`ArtGenSetProcessing`), null until the first Accept all ("Accept all"); a manifest without the key reads as null.
- `atlas` is the group an image set's sprites join (`artgen_enqueue`'s, else the preset's; only an image set has one) and `reference` the picture every job's run starts from or is styled after (`Reference/CLAUDE.md`). Both are taken at enqueue, never changed, and additive, so the format stays: an older manifest reads as none, an older editor ignores the key. A malformed `reference` is an error that names it and its key.
- A job with `accepted` and not `kept` is **live**: the app holds its pick and the other variants are alternatives to switch to. `kept` is written always; a manifest from before it existed has `accepted` without the key and reads as **kept**, so nothing becomes live by itself.
- `file` and `provenance` are relative to the set folder with `/`, so the folder can be moved.
- `target` is written only for a set whose jobs run on "My GPU machine" (`../Gpu/CLAUDE.md`, "In the session"), so the key is additive too; a value this editor does not know is an error.
- Reading is checked: a wrong type, a bad or duplicate job name, an unknown job state, a `pick` that is not a seed of the job's variants or another `manifest` number is an error that says where, never an abort; unknown keys are ignored, so a later writer of the same format can add keys; of two equal keys the first is read, a UTF-8 BOM is skipped; a job without `more` reads as none.

**Unsaved.** A write that fails keeps its reason in `ArtGenSet::unsaved` (never in the file); the action itself has happened and answers success. While it is set the answers about the set (`artgen_pick`, `artgen_accept_set`, `artgen_keep`, `artgen_retry`, `artgen_more`, `artgen_cancel` of a job or set, `artgen_set`, a choice of `artgen_inbox` and the sets of `artgen_state`) carry `unsaved: "<reason>"`, a failed `artgen_accept_set` or `artgen_keep` appends it to its message, and the Set tab and the Art Inbox say it. `RetryUnsavedSets` writes it again every `kArtGenManifestRetry`, from the panel model's frame; `SetAppRoot` tries once before it drops the sets. `EnqueueSet` alone fails instead.

## On disk

`<app root>/artgen/out/<set>/<job>/<job>_<seed>.<ext>` (+ `.artgen.json`) and `<set>/manifest.json`. The folder is git-ignored in an app and kept for review; nothing deletes a set.

- A bad set name is refused by `WriteManifest`, so no path leaves `artgen/out/`. A new set never takes a folder that exists (`NewSetFolderFree`), with or without a manifest, so it writes into no other set's files, nor over a manifest that did not parse.
- `LoadSets`: **the folder's name is the set's name**. A job that was `Pending` or `Running` comes back `Cancelled` in memory; the file is not rewritten until the next change. A manifest that does not read or a folder with an invalid name is skipped with one warning and never touched.
- The `reference` of a set read from disk is held to the app root (`ArtGenReferenceOutside`) before a job hands it to the service as the request's; one `EnqueueSet` was handed in this session is not, and the manifest never says which it was.
- `AbsoluteInSet` refuses a path with `..` and an absolute or network one outside the app root: a manifest comes with a copied project, and showing a set or Accept all reads what it names.

## The queue

The session runs the sets through the one run it already has; the service's poll gets the usual `request` with `outDir` and `name`.

- A set of "My GPU machine" needs no service: its jobs start from `TickGpu`, one order each, and it waits for the sign-in as another waits for its provider.
- **One job at a time, first in first out** (`PumpSets`; a retried set with nothing waiting goes behind the others). It runs from the poll, from `TickGpu` and from the end of a run, never from `EnqueueSet`: **no poll, no job of the service**. A set that waits for its provider (`ArtGen/Provider/CLAUDE.md`, "Readiness") keeps its place and holds back no other.
- While a set is active, `Request`, `RequestSetup` and `artgen_generate` refuse (`IsBusy`); `EnqueueSet` does not. A set that only waits for a provider the polling service says is not ready refuses nothing, so a provider without a key or not installed locks nobody out: it goes once its provider is ready and no run or setup is in work.
- **Cancel.** A `Pending` job is cancelled at once, the running job through `Cancel` (`ArtGen/CLAUDE.md`, "The contract"); cancelling a set cancels its pending jobs first, so the line moves on to the next set. **Disconnect** ends only the running job; the others stay `Pending`.
- **Retry** forgets the earlier try: the new one writes the same files under the same seeds.
- **More variants** (`artgen_more`) queues a set that is not active again: every `Done` row that is not kept and has room, so the new images are alternatives to the pick. One seed per call keeps the rows' look together: drawn from the service's range and free in every row that runs, so no file is overwritten. The cap (`kArtGenJobMaxVariants`) only gates this call: a row's extra images from `regenerate` can take it past.
- **The set's kind** comes from the service's catalog, empty until the first poll, so `EnqueueSet` only guesses `image`; `StartJob` reads it again and the kind of a reported variant overrides it.
- `SetAppRoot` reads the sets only when the root changes: the panel calls it at every switch of the run mode, and a reload would turn a running job into `Cancelled`.

## Control methods

`.claude/rules/control-artgen-api.md`; all keep nothing on a refusal. `artgen_enqueue` never says `artgen_busy`: a second set joins the line. `artgen_more` is refused whole (a single run in work does not refuse it, the rows wait).

## Accept all

`ArtGenSession::AcceptSet` (`artgen_accept_set`) writes a **candidate of every job** into the app under the **job's name**, through the acceptors of the single Accept (a sound as the clip `assets/artgen/<name>.wav` with default settings, a model as `assets/artgen/<name>.glb`; no node). The candidate is the pick, else, for images only, the first variant: a sound or a model needs a pick on every row, because only a person listens or looks. The set is checked as a whole first, and a refusal touches nothing: it is not active, every row that is neither kept nor replaced has a candidate and is not failed or cancelled (a job cannot be dropped, it is retried first), and every row to write has a valid name, the candidate's file of the set's kind and its provenance when the manifest names one (the file system is asked, the manifest is not trusted).

Then the rows go in order. An image set runs inside the session's accept batch (`ArtGenLibraryBatch`): the library is saved once after the last file and the group's pack, only then does each row get its pick and `accepted`, and the manifest is written once, so it never names a row whose library entry a failed save rolled back (that failure marks no row). A sound set marks per row. A failure halfway names the row, its position and the rows done, and stops: the marks of the rows done stay, and **calling it again is the repair** (an accept replaces the same name). A **kept** or **replaced** row is skipped, not refused (`{job, kept: true}`, `{job, replacedBy: <set>}`), so the other rows still go in. A row already live is written again from its current pick.

**An atlas group.** A set with `atlas` writes each row into the group loose and packs it once after the last row, **inside the open batch, before `EndAcceptBatch`**, so nothing reaches `TextureLibrary.xml` before the batch's one save; a pack that rewrote the atlas file calls `NoteRepacked`, so a failed save restores the library and says the rects no longer match the file. With no packer installed each row packs by itself. A failed pack still saves and marks the rows done (calling again, or Pack under the library file in Files, repairs it); a failed row packs nothing. A switch of a live row repacks at once.

**One frame for an image set.** The files of a set keep their relative size (a pawn smaller than a king), so one frame cuts and scales them all. At the **first Accept all** the session measures every variant of every Done job (the alternatives too), with the settings of the set's preset (a draft: its own `accept` or the defaults; by name: the saved preset's), and stores `processing` with the first row written (a refusal or a failed first row stores nothing). **From then on the frame never moves** (it survives Keep and a reload): Accept all again, a switch and Keep write through it, so every alternative has the same output size. Editing the preset does not reach the set; another frame takes a new set. A variant whose drawn box is outside the stored frame fails in the acceptor (More variants after the frame is fixed, or `frameOf`).

- **Legacy.** A set with an accepted row and no `processing` (`IsLegacyAccepted`) keeps writing full frames, so its rows never differ in scale.
- **`frameOf`** (`artgen_enqueue`) copies another set's `processing` into the new set: a one-row replacement set would otherwise get a frame of its own and its object would come out as big as a king.

**Live rows and switching.** `PickVariant` (`artgen_pick`) on a live row **switches**: it checks the variant and its files, writes it under `accepted.as`, and only then sets `pick` and `accepted.date`, so a failed write leaves the manifest as it was (after a library failure with the PNG already in, the message says the app's file was replaced). A pick of the seed the row already has writes only when the app's file is another generation now (`../CLAUDE.md`, "Accept") and no newer set holds the name. On a row that is not accepted a pick is bookkeeping only. A switch does not check that the set is idle.

**Replaced rows.** The app has one file per name, so two sets can hold a live row under the same name, in any letter case: the set whose row of that name and kind has the later `accepted.date` owns the file (`FindNewerOwner`; `NewAcceptDate` makes a new date strictly later, a tie in an older manifest goes to the set later in the list). The other row, live or kept, is **replaced by** that set: a switch or a Keep of it is refused naming the set, because either would overwrite the newer candidate or record a seed the app does not hold. Keep all skips such rows.

## Keep

`KeepSet(set, job?)` (`artgen_keep`) makes a live row final: the **Keeper** (the editor's writes `"kept"` to the provenance file) first, then `KeepJob`, and the manifest is written after each row. A failed Keeper leaves its row live, the earlier rows kept; call again for the rest. A row whose file in the app is another generation now fails the same way, before the Keeper: it would record a seed the app does not hold; pick a variant of the row again. No switching after and no un-keep: make a new set. **A set that runs is `artgen_busy`** (a more-run would grow a kept row). An agent never keeps: the person sees the scene first.

## The panel

`ArtGenSetPanel` keeps no state of a set and calls the session functions the control methods call, so the two cannot differ.

- **Queue** takes the preset of the form above the tabs (a draft unless saved and unchanged) with the Set tab's own count and seed, not the Generate tab's, and the reference slot as `ArtGenSlotToSend` gives it for the preset's kind (with a model preset every job makes its model from that one picture, and the subjects only name the jobs).
- **A click on a variant** picks it; on a live row it **switches** the app, so the scene follows at once. A kept or replaced row's cells ignore the click but stay drag sources (a drop never touches the manifest). A click on a model variant also shows it (`../Model3D/CLAUDE.md`, "Sets").
- **Pictures live with the rows on screen.** A row loads them when the list clipper shows it and evicts them in the frame it is not drawn; all go when another set is selected, the tab is hidden or the panel dies. The clipper needs every row at the height of a full one.
