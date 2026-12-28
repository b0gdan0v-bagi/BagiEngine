#include "ControlStepClock.h"

#include <BECore/Time/PlayPause.h>

namespace BECore {

    void ControlStepClock::RequestManualSteps(uint32_t frames, double seconds) {
        if (_manual && _pause != nullptr) {
            _pause->RequestSteps(frames, seconds);
        }
    }

    bool ControlStepClock::StepPausedGame(uint32_t frames, double seconds) {
        if (_manual || _pause == nullptr || !_pause->IsPaused()) {
            return false;
        }
        _pause->RequestSteps(frames, seconds);
        return true;
    }

}  // namespace BECore
