# Rendering on demand

- Version: 0.34.3
- Entry: render-on-demand
- Date: 2026-12-03
- Bump: patch

## Added
- `<framePacing mode="OnDemand"/>` in `config/ApplicationConfig.xml` (`decorativeFps`, `decorativeIdleSeconds`, `lowPower`) and the flag `--frames=always|on-demand`: the main loop runs a frame only when something asks for one, else it sleeps. The default is `Always`, as before.
- `FrameDemand` (`CoreManager::GetFrameDemand()`: `Hold`, `Need`, `Request`, `WakeAtGameTime`, `WakeAt`) and `WakeMainLoop()` for another thread. Tweens, particles, the in-game UI, tutorials, tasks, the control API, the file watcher, audio and the room client ask by themselves. What a game has to do before it opts in: `BECore/Time/CLAUDE.md`, "The loop".
- `TweenSettings::frameClass`: the frame class of a tween, when it is not the default one.
- `Time::SkipWait`: game time moves over a sleep only as far as somebody awaits it.
