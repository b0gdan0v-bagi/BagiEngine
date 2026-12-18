# macOS app: quits on a Mac without the Vulkan SDK; the window is still created with SDL_WINDOW_VULKAN although the app draws over Metal

- Version: 0.53.5
- Entry: macos-app-no-vulkan-window
- Date: 2026-12-18
- Bump: patch

## Changed
- A window whose config names `SdlGpuRendererBackend` is created without `SDL_WINDOW_VULKAN`, so the macOS app starts on a Mac with no Vulkan driver.
- When a Vulkan window cannot be created, the window is made once more without the flag and the `fallbackRenderer` of `ApplicationConfig.xml` is used, instead of quitting.
- The app smoke tests hide every Vulkan driver.
