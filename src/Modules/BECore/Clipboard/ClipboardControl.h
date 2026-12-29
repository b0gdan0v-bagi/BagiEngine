#pragma once

#include <cstdint>

namespace BECore {

    class ControlService;

    /// Frames a `clipboard_get` or `clipboard_paste` waits for the clipboard before it fails with `clipboard_timeout`
    inline constexpr uint32_t kMaxClipboardWaitFrames = 600;

    /**
     * @brief Registers the clipboard methods of the control API, so a test script can fill and read the clipboard and simulate the paste shortcut.
     *
     * `clipboard_set` answers in `ok` what `Clipboard::SetText` returned. `clipboard_get` answers once the read has run; `clipboard_paste` once
     * `Clipboard::RequestPaste()` is delivered, so a `PasteEvent` has reached the game. The waits last frames of zero seconds, so they work with
     * the manual clock.
     *
     * Registering twice replaces the handlers.
     */
    void RegisterClipboardControl(ControlService& service);

}  // namespace BECore
