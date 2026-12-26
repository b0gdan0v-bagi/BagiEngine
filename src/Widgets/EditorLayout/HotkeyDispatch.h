#pragma once

namespace BECore {

    class HotkeyMap;

    /**
     * @brief Emits the command of every chord of @p hotkeys pressed in this frame, and of a row's `extraChord` that the map gives to nobody. Needs a frame in
     * progress
     *
     * Nothing while a popup is open: the keys belong to it. A fixed command is left to whoever reads its chord from the raw event, unless its row is
     * `idleOnly`: that one runs only while no text field, of ImGui or of the game, has the keyboard (the chord belongs to the typing there) and no item is
     * active (a drag in progress is an edit that is not recorded yet).
     */
    void DispatchEditorHotkeys(const HotkeyMap& hotkeys);

}  // namespace BECore
