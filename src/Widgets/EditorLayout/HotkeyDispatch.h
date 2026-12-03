#pragma once

namespace BECore {

    class HotkeyMap;

    /**
     * @brief Emits the command of every chord of @p hotkeys pressed in this frame. Needs a frame in progress
     *
     * Nothing while a popup is open: the keys belong to it. A fixed command is left to whoever reads its chord from the raw event, unless its row is
     * `idleOnly`: that one runs only while no text field has the keyboard (it takes back its own typing with the same keys) and no item is active (a drag
     * in progress is an edit that is not recorded yet).
     */
    void DispatchEditorHotkeys(const HotkeyMap& hotkeys);

}  // namespace BECore
