#pragma once

#include <cstdint>

namespace BECore {

    /**
     * @brief Where a gesture of an editor ends, so that all one gesture changes is one step: a gesture is what one active item of a UI does (a drag, the
     * typing into a field)
     */
    class EditGesture {
    public:
        /**
         * @brief Whether the gesture of the last call is over: no item is active now, or another one than then
         *
         * Asked once per frame, ahead of what the frame may edit, with the id of the active item (0 for none); a true answer is the moment to seal the
         * open step. An item taken up since the last call made the changes recorded since then, so the answer for it is no: their step stays open.
         */
        [[nodiscard]] bool Ended(uint32_t activeItem) {
            const bool ended = activeItem == 0 || (_item != 0 && activeItem != _item);
            _item = activeItem;
            return ended;
        }

    private:
        uint32_t _item = 0;  // the one that was active at the last call
    };

}  // namespace BECore
