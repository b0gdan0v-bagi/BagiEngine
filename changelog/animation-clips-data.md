# Animation clips as data: tracks bound to fields by reflection paths, played, mixed and seeked on a node

- Version: 0.47.2
- Entry: animation-clips-data
- Date: 2026-12-11
- Bump: patch

## Added
- Animation clips are data (`src/Modules/BECore/Clips/`): a clip is a config `config/<Name>.xml` with the document element `Clip` (or embedded in a node file), made of tracks of keys (Float, Bool, Color, Vec2, with easing) that write fields of the node and the nodes below it by reflection paths (`child/<name>/component/<Type>/<field>`); `LoadClip`, `PlayClip` (one `Timeline` through `TweenManager::Play`) and `CheckClip`. A track whose path or type does not resolve is one logged error and is skipped. Adapt: nothing; a game writes clip configs of its own (`docs/guide/animation-clips.md`).
- `AnimationPlayerComponent`: a clip by config name (`clipName`) or written in the node file (`clip`), `playOnStart`, `speed`; `Play`, `Stop`, `Seek`, `SetSpeed` and layers (`PlayLayer`, `CrossFade`, fades, weights over `ClipMixer`); `content_validate` reports tracks that do not resolve. Adapt: nothing; add the component to a node.
- Named events on a clip's time line (`AnimationEvents::ClipEvent` to the game, never fired by a seek) and sub-tracks on a stretch of the time line: a nested clip, a particle effect, a sound. Adapt: nothing.
- `Timeline::Seek` / `GetTime`, `TweenHandle::Seek` / `SetSpeed` / `GetTime` and `TweenManager::Seek` / `SetSpeed`: put a played timeline at any time without firing callbacks, and change its pace. Adapt: nothing.
- The fuzz target `ClipFile` for the clip reader, and the guide page `docs/guide/animation-clips.md`. Adapt: nothing.
