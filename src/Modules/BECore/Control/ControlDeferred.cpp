#include "ControlDeferred.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ControlStepClock.h>
#include <BECore/Logger/LogEvent.h>

namespace BECore {

    ControlDeferred::ControlDeferred(ControlService& service, ControlStepClock& clock) : _service(service), _clock(clock) {}
    ControlDeferred::~ControlDeferred() = default;

    void ControlDeferred::Settle(UniquePtr<ControlCall> call) {
        if (call->IsAnswered()) {
            return;
        }

        if (call->_parked) {
            call->_parked = false;
            _service.EndActingRun(*call);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(call->_parkSeconds));
            _parked.push_back({std::move(call), deadline});
            return;
        }

        if (call->_deferFrames == 0) {
            LOG_ERROR("[ControlService] the handler of '{}' gave no answer", call->GetMethod());
            call->Fail(ControlErrors::kInternalError, "the handler gave no answer");
            return;
        }

        if (_pending) {
            // Only a method that bypasses the barrier can get here while another call is pending
            LOG_ERROR("[ControlService] '{}' cannot defer its answer while '{}' is pending", call->GetMethod(), _pending->GetMethod());
            call->Fail(ControlErrors::kInternalError, "a call that bypasses the barrier cannot defer its answer");
            return;
        }

        _pendingFramesLeft = call->_deferFrames;
        _pendingSeconds = call->_deferSeconds;
        _clock.RequestManualSteps(_pendingFramesLeft, _pendingSeconds);
        call->_deferFrames = 0;
        _service.EndActingRun(*call);
        _pending = std::move(call);
    }

    void ControlDeferred::EndFrame() {
        if (_pending && --_pendingFramesLeft == 0) {
            CompletePending();
        }
        ServeParked(true);
    }

    void ControlDeferred::CompletePending() {
        UniquePtr<ControlCall> call = std::move(_pending);
        const ControlCall::DoneFn done = std::move(call->_done);
        if (done) {
            _inFrameEnd = true;
            _service.RunContinuation(*call, done);
            _inFrameEnd = false;
        }
        Settle(std::move(call));  // answered by done, deferred again, or an internal_error
    }

    void ControlDeferred::ServeParked(bool frameEnded) {
        if (_parked.empty()) {
            return;
        }
        // A call that stays or parks again goes into the fresh list, so `done` may park, defer or register freely
        Vector<ParkedCall> waiting = std::move(_parked);
        _parked.clear();
        const auto now = std::chrono::steady_clock::now();
        for (ParkedCall& entry : waiting) {
            ControlCall& call = *entry.call;
            if (!(now >= entry.deadline || (call._parkReady && call._parkReady()))) {
                _parked.push_back(std::move(entry));
                continue;
            }
            UniquePtr<ControlCall> owned = std::move(entry.call);
            const ControlCall::DoneFn done = std::move(owned->_done);
            call._parkReady = {};
            if (done) {
                const bool wasInFrameEnd = std::exchange(_inFrameEnd, frameEnded);
                _service.RunContinuation(*owned, done);
                _inFrameEnd = wasInFrameEnd;
            }
            Settle(std::move(owned));  // answered by done, parked or deferred again, or an internal_error
        }
    }

    void ControlDeferred::Shutdown(const ControlError& error) {
        if (_pending) {
            UniquePtr<ControlCall> call = std::move(_pending);
            call->Fail(error);
        }
        Vector<ParkedCall> parked = std::move(_parked);
        _parked.clear();
        for (ParkedCall& entry : parked) {
            entry.call->Fail(error);
        }
    }

}  // namespace BECore
