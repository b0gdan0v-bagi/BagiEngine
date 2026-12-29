# The application starts through one function

- Version: 1.95.0
- Entry: app-start-one-fabric
- Date: 2026-12-29
- Bump: minor

## Added
- `CreateSdlApplication()` (`CoreSDL/SDLApplication.h`) creates the window, the renderer, the sound and the events of an application. `type="SDL3ApplicationFabric"` of `ApplicationConfig.xml` starts it, so no config changes.
- The reflection generator reads a class with an attribute before its name (`class [[deprecated("...")]] Foo`).

## Changed
- `ApplicationFabric`, `IApplicationFabric` and `SDL3ApplicationFabric` are deprecated: use `CreateSdlApplication`. A fabric that an app registers itself still starts, with a warning at compile time, until the next major release.
- `ApplicationMainAccess` and `EventsProviderManager::UnregisterProvider` are deprecated without a replacement: the engine does not use them.
