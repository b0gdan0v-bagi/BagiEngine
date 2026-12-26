#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>
#include <imgui.h>

namespace BECore {

    class HotkeyMap;

    /// Where the search field stands on the screen
    struct FindFieldRect {
        ImVec2 min;
        float width = 0.0f;
    };

    /**
     * @brief The search field of the top bar: a button that looks like a field and runs `view.commandPalette`, with its chord at the right
     *
     * The chord named is the command's second, fixed one while the hotkey map gives it to no other command, else the command's own. ImGui calls: a frame in
     * progress is required.
     */
    class FindField {
    public:
        /// Draws the field where the next item of the bar goes
        void Draw(const HotkeyMap& hotkeys);

        /// Where the field was drawn in this frame; none when it was not
        [[nodiscard]] Optional<FindFieldRect> GetRect() const;

    private:
        String _chord;  // made again only when the map's revision moved
        Optional<uint64_t> _chordRevision;
        FindFieldRect _rect;
        int _drawnFrame = -1;
    };

}  // namespace BECore
