#pragma once

#include <cstdint>

namespace BECore {

    class PlayPause;

    /**
     * @brief Which clock the deferred calls of a ControlService count their frames on, and what they ask the pause of the game for.
     *
     * The manual clock is a pause (Control/CLAUDE.md, "Manual clock and `step`"); without an attached pause nothing is asked for. Main thread only.
     */
    class ControlStepClock {
    public:
        void SetManual(bool enabled) {
            _manual = enabled;
        }

        [[nodiscard]] bool IsManual() const {
            return _manual;
        }

        void SetPause(PlayPause* pause) {
            _pause = pause;
        }

        [[nodiscard]] PlayPause* GetPause() const {
            return _pause;
        }

        /// With the manual clock: asks the pause for the frames a pending call waits for, since no frame runs by itself
        void RequestManualSteps(uint32_t frames, double seconds);

        /// On a real clock that is paused: asks the pause for the steps, since a held frame moves nothing. False, with nothing asked, otherwise
        [[nodiscard]] bool StepPausedGame(uint32_t frames, double seconds);

    private:
        bool _manual = false;
        PlayPause* _pause = nullptr;
    };

}  // namespace BECore
