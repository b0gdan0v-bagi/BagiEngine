#include "WindClock.h"

#include <BECore/Animation/AnimationFrameClass.h>

namespace BECore {

    double WindClock::Stand(double now) {
        if (!_time) {
            _time = now;
        }
        return *_time;
    }

    double WindClock::Advance(double now, bool moves, FrameDemand& demand) {
        if (!_time) {
            _time = now;
        } else if (*_time != now && !demand.IsDecorativeHeld()) {
            _time = now;
            // Time that stands (a pause) leaves the picture as it is, so it asks for nothing
            if (moves) {
                demand.Need(AnimationFrameClass::DecorativeLoop);
            }
        }
        return *_time;
    }

}  // namespace BECore
