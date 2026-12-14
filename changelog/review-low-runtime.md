# Review cleanup, scene, application, TaskSystem, network and platform modules (SDL, Vulkan, RmlUi, stress): Low findings

- Version: 0.46.0
- Entry: review-low-runtime
- Date: 2026-12-11
- Bump: minor

## Added
- `BECore/Utils/AsciiText.h` (`AsciiText::ToLower`, `EqualsIgnoreCase`, `TrimBlanks`, `ParsePort`, ...) is the one copy of the ASCII text helpers of the runtime modules, and `IsImageFileExtension(extension)` (`CoreSDL/ImageFile.h`) the one list of image extensions of the SDL, Vulkan, SdlGpu and WebGl texture loaders. Adapt: nothing.
- `kWebSocketDefaultMaxMessageBytes` (`RemoteControl/WebSocketFrame.h`) is the default message limit of the WebSocket parser, listener and client; the browser room transport caps its event queue. Adapt: nothing.

## Changed
- `LowerAscii`, `EqualsIgnoreCase` and `TrimHeaderValue` of `RemoteControl/WebSocketHandshake.h` are deprecated for one merge. Adapt: use `AsciiText::ToLowerString`, `AsciiText::EqualsIgnoreCase`, `AsciiText::TrimBlanks`.
- `audio_set` refuses a volume outside 0 to 1; `RmlUiDocumentComponent::SetMarkup` loads the new document before it unloads the old one; a Vulkan single-time submit waits on its own fence, not on the whole queue; Vulkan results that nothing checked are logged through `VulkanSucceeded`. Adapt: nothing.

## Breaking
- `TaskStatus::Failed`, `TaskError::Timeout`, `TaskError::InvalidState` and `TaskSystem/TaskStatistics.h` are gone (nothing set or read them). Adapt: drop the cases and the include.
- `Room::AddMember` and `RoomHub::AdmitMember` lose their unused `now` argument. Adapt: drop the argument.
- `InstallWebCanvasResize` and `GetWebSafeArea` of `CoreSDL/SDLWebCanvas.h` become the class `WebCanvas` that `SDLMainWindow` owns. Adapt: a game that called them goes through `SDLMainWindow`.
