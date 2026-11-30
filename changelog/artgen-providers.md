# Art generation: a provider per preset, Gemini besides the local ComfyUI, with price and spend limits

- Version: 0.31.33
- Entry: artgen-providers
- Date: 2026-11-30
- Bump: patch

## Added
- A style preset names its provider (`comfyui` or `gemini`, `tools/artgen/presets/*_gemini.json`); the art generation service runs the Gemini image API through `GEMINI_API_KEY`, with a price per image, a spend record and the limits `maxCost` per run and per day (`tools/artgen/CLAUDE.md`, `tools/artgen/gemini/CLAUDE.md`). Adapt: nothing; a game's presets without a provider stay on ComfyUI. With `GEMINI_API_KEY` set a Gemini preset is paid: run the bridge with `--generator fake` to look at the panel.
- The Generate panel and the `artgen` skill follow the preset's provider: a reference picture, the price and the spend so far, and a refusal when a run would pass `maxCost`. Adapt: nothing.

## Changed
- The generator interface takes a provider request instead of a ComfyUI graph (`src/Widgets/ArtGen/Provider/`). Adapt: nothing, unless a game's tool called the generator directly with a graph.
