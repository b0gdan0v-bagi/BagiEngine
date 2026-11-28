# Mobile lifecycle: background and foreground, Back, low memory, a lost GPU device, vibration

- Version: 0.31.7
- Entry: mobile-platforms
- Merge: 2
- Date: 2026-11-28
- Bump: patch

## Added
- `CoreManager::GetLifecycle()` (`BECore/Lifecycle/AppLifecycle.h`): `LifecycleEvents::EnterBackgroundEvent` (save there), `EnterForegroundEvent` and `LowMemoryEvent`, from SDL's event watch; in the background the sound is suspended and no frame is drawn, and the time away is no frame (`Time::Rebase`). Adapt: a game that must not lose progress saves in `EnterBackgroundEvent`.
- Back: `AppLifecycle::AddBackHandler` / `RemoveBackHandler`, a stack asked newest first; when no handler takes the press the app quits. Adapt: a screen that goes back on Back adds a handler while it is shown.
- `CoreManager::GetDevice()` (`BECore/Device/Device.h`): `Vibrate(seconds, strength)` and `SetKeepScreenOn`. Adapt: nothing.
- `RenderEvents::DeviceResetEvent`: the SDL backend makes its file textures, render targets, glyph atlases, UI box textures and ImGui's font again after a lost device. Adapt: a game that keeps a texture of `IRenderer::CreateTexture()` makes it again on the event.
- `IAudioBackend::SetSuspended` (a default that does nothing), `AudioManager::SetSuspended`, `ResourceManager::TrimCache`, `ResourceCache::ForEach` / `RemoveUnused`. Adapt: nothing.
- Preset `android-release-stats`; three fingers on a touch screen toggle the profiler overlay; `tools/mobile/android_apk.py run --lifecycle`, `pull` and `build --debuggable`. Adapt: nothing.

## Changed
- `SDLK_AC_BACK` is no longer a `KeyDownEvent` / `KeyUpEvent`: it goes to `AppLifecycle::HandleBack()`. Adapt: a game that read the key adds a Back handler instead.
