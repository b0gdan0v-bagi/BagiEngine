# Audio: the volume and the mute reach clips SDL resamples

- Version: 0.34.6
- Entry: audio-gain-resampled
- Date: 2026-12-03
- Bump: patch

## Changed
- A clip or a music track whose sample rate is not the device's is played at the volume of its sound, bus and master, and is silent when muted; SDL 3.2.0 played most of it at full volume. A game whose volumes were tuned by ear may sound quieter.
