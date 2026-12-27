#include "ControlIdleExit.h"

#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlService.h>

namespace BECore {

    bool ControlIdleExit::Update(const ControlService& service, std::chrono::steady_clock::time_point now) {
        if (_limit == std::chrono::seconds::zero()) {
            return false;
        }
        const uint64_t activityVersion = service.Activity().GetVersion();
        const uint64_t answeredCalls = service.GetAnsweredCallCount();
        const bool inUse =
            service.GetServerStatus().clients > 0 || service.HasPendingCall() || service.Jobs().HasRunningJob() || activityVersion != _activityVersion || answeredCalls != _answeredCalls;
        if (inUse || !_idleSince) {
            _idleSince = now;
            _activityVersion = activityVersion;
            _answeredCalls = answeredCalls;
            return false;
        }
        return now - *_idleSince >= _limit;
    }

}  // namespace BECore
