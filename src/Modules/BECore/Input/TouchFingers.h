#pragma once

#include <BECore/Types/Types.h>
#include <SDL3/SDL_touch.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief A shortcut of a touch screen, which has no keyboard for a chord: true once when the fingers down at the same time reach @p kCount,
     * then not again until every finger is up. Pure (fed with the ids of SDL's finger events), so a test needs no screen
     */
    template <uint32_t kCount>
    class TouchFingers {
    public:
        /// A finger came down; true when it completes the gesture
        bool OnFingerDown(SDL_FingerID finger) {
            for (uint32_t index = 0; index < _count; ++index) {
                if (_down[index] == finger) {
                    return false;
                }
            }
            if (_count < kCount) {
                _down[_count++] = finger;
            }
            if (_count == kCount && !_fired) {
                _fired = true;
                return true;
            }
            return false;
        }

        /// A finger went up or was cancelled
        void OnFingerUp(SDL_FingerID finger) {
            for (uint32_t index = 0; index < _count; ++index) {
                if (_down[index] == finger) {
                    _down[index] = _down[--_count];
                    break;
                }
            }
            if (_count == 0) {
                _fired = false;
            }
        }

    private:
        /// A finger past the gesture's count is not kept: the gesture is done by then
        Array<SDL_FingerID, kCount> _down{};
        uint32_t _count = 0;
        bool _fired = false;
    };

}  // namespace BECore
