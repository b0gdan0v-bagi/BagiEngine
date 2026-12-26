# Art sources

Where art can be made, in one place: `ArtGenSession::BuildSources()`, the answer of `artgen_sources` (`.claude/rules/control-artgen-api.md`). It reads only what the session already holds, so it adds no reader and no transport, and it never waits: what is not known is left out, never shown as 0 or false.

| Source | What it can tell | What it cannot |
|---|---|---|
| This computer, Gemini | the service's polls (state, the provider row's kinds) and this editor's own runs and waiting jobs | anything with no service polling, beyond whether this editor can start one |
| My GPU machine | `/status` of the server (machine, presets, so the kinds) and the `queued` and `running` orders of the Art Inbox's list, those the token sees | which models are installed (a run says what is missing); a job of the CI that holds its GPU shows as `busy` alone |
| CI | nothing | the CI's site has no order API and the editor holds no CI address, so it is a fixed row: it is ordered on its page |

**The default** is where a `comfyui` preset runs when a request names no target (`Gpu/CLAUDE.md`, "In the session"): this computer or My GPU machine. Gemini is what a preset's `provider` names and the CI cannot be ordered from here, so neither can be the default. A pick in the Generate panel's provider combo is the same choice. It is of the computer, not of the project.

## The panel

`config/panels/ArtSourcesPanel.xml` over `ArtSourcesPanelModel` (no ImGui): Assets, Art Sources (`view.artSources`), with `Refresh` and a `Use` per row that can become the default.

- It is `BuildSources()` in words, so the panel and `artgen_sources` cannot differ.
- While open and signed in it asks the server again on the period of the Generate panel's status line and wakes the editor for it. It moves no order and no list itself: the Generate panel's and the Art Inbox's models tick those.
- The view is made again only when the session or the inbox's reader moved, or the service went away (silence moves no version), so a steady frame allocates nothing.
- The host offers it where it offers the Art Inbox, so also in an editor with no bridge.
