# Editor: no particle effect editor with live preview and presets

- Version: 0.45.7
- Entry: editor-particle-editor
- Date: 2026-12-09
- Bump: patch

## Added
- The editor's Particle Editor panel: the selected emitter previewed live in the Edit state (play, pause, restart, burst), its bounds drawn in the Viewport, every panel edit one undo step, and presets (fire, smoke, sparks, confetti, from `config/ParticlePresets.xml`) applied or saved. Adapt: nothing; the editor build of a game gets it, and a game may add its own `config/ParticlePresets.xml`.
- `ParticleEmitterComponent::AdvancePreview`, `ResetPreview` and `BurstAtCenter`: an emitter stepped and reset with no scene update, for a tool's preview. Adapt: nothing.
