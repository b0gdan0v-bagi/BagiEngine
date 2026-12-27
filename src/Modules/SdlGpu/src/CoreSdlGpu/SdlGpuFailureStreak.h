#pragma once

#include <utility>

namespace BECore {

    /**
     * Which failures of the SDL calls a frame makes every time are worth a log line: on a lost device they fail at the frame rate. A streak runs
     * over the frames with a failure in them and ends with a submitted frame that had none.
     */
    class SdlGpuFailureStreak {
    public:
        /// A new frame begins
        void BeginFrame() {
            _frameFailed = false;
        }
        /// A call of the frame failed; true for the first failure of the streak
        [[nodiscard]] bool Fail() {
            _frameFailed = true;
            return !std::exchange(_failing, true);
        }
        /// The frame was submitted
        void Submit() {
            _failing = _failing && _frameFailed;
        }

    private:
        bool _failing = false;
        bool _frameFailed = false;
    };

}  // namespace BECore
