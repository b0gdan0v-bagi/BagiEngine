#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Types/Types.h>
#include <chrono>

namespace BECore {

    class ControlCall;
    class ControlService;
    class ControlStepClock;

    /**
     * @brief The calls of a ControlService that answer later: the pending one (ControlCall::DeferFrames), which is the barrier, and the parked ones (ControlCall::Park).
     *
     * A part of the service: their `done` runs through it. Main thread only.
     */
    class ControlDeferred {
    public:
        ControlDeferred(ControlService& service, ControlStepClock& clock);
        ~ControlDeferred();

        ControlDeferred(const ControlDeferred&) = delete;
        ControlDeferred& operator=(const ControlDeferred&) = delete;

        /// Takes a call whose handler or `done` has returned: drops an answered one, keeps a parked or deferred one, and answers any other with internal_error
        void Settle(UniquePtr<ControlCall> call);

        /// Counts the pending call down and completes it at zero, then answers the parked calls that are ready or out of time
        void EndFrame();

        /// Runs the `done` of every parked call whose condition holds or whose time is up, in the order they were parked. @p frameEnded: the frame has ended (EndFrame)
        void ServeParked(bool frameEnded);

        /// Answers the pending call, then the parked ones in the order they were parked, with @p error
        void Shutdown(const ControlError& error);

        /// Whether a deferred call waits for frames. False while its `done` runs
        [[nodiscard]] bool HasBarrier() const {
            return _pending != nullptr;
        }

        [[nodiscard]] bool HasWaitingCall() const {
            return _pending != nullptr || !_parked.empty();
        }

        /// Seconds each frame of the pending call lasts; the last value stays once the call has ended
        [[nodiscard]] double GetStepSeconds() const {
            return _pendingSeconds;
        }

        /// Whether the `done` that runs now runs at the end of a frame, so the running frame no longer counts
        [[nodiscard]] bool IsInFrameEnd() const {
            return _inFrameEnd;
        }

    private:
        struct ParkedCall {
            UniquePtr<ControlCall> call;
            std::chrono::steady_clock::time_point deadline;
        };

        /// The deferred call whose frames have passed: runs its `done`, then settles it
        void CompletePending();

        ControlService& _service;
        ControlStepClock& _clock;
        UniquePtr<ControlCall> _pending;
        Vector<ParkedCall> _parked;  // in the order parked; no barrier, so requests run past them
        uint32_t _pendingFramesLeft = 0;
        double _pendingSeconds = kDefaultStepSeconds;
        bool _inFrameEnd = false;  // EndFrame is running the done function of a deferred or a parked call
    };

}  // namespace BECore
