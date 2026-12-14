#pragma once

#include <BECore/Input/FingerPointers.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>

union SDL_Event;

namespace BECore {

    /// How many fingers the viewport follows: a pan and a pinch need no more
    inline constexpr size_t kViewportMaxFingers = 2;

    /**
     * @brief Where the first two fingers of a touch screen are, in ImGui's screen units.
     *
     * ImGui sees one pointer (the first finger, as SDL's synthesized mouse), so a pinch takes the second finger's place from SDL's finger events. Pure:
     * no ImGui context and no window; the caller says where the main viewport is. A third finger gets no place, and a trackpad or a pen is no finger
     * (IsWindowFinger, the filter the game's events use).
     */
    class ViewportFingers {
    public:
        /**
         * @brief Takes a finger event of a window: down, motion, up or cancelled; anything else changes nothing.
         * @param origin the main viewport's Pos: with ImGui's multi-viewport the pointer is in desktop coordinates, so it is not (0, 0)
         * @param size the main viewport's Size; the place is origin + the event's normalized position * size
         */
        void OnEvent(const SDL_Event& event, Vec2 origin, Vec2 size);

        /// Forgets every finger, e.g. when the window loses focus and its up events may never come
        void Clear();

        [[nodiscard]] size_t Count() const {
            return _fingers.Count();
        }

        /// The place of the k-th finger in the order of arrival: the first is the one SDL turns into the mouse. Zero for k at or past Count()
        [[nodiscard]] Vec2 Position(size_t k) const;

    private:
        FingerPointers _fingers;
        Array<Vec2, kMaxFingerPointers> _places{};
    };

}  // namespace BECore
