#include "ControlIdleExit.h"

#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlService.h>

namespace BECore {

    bool ControlIdleExit::Update(const ControlService& service, std::chrono::steady_clock::time_point now) {
        if (_limit == std::chrono::seconds::zero()) {
            return false;
        }
        const uint64_t activityVersion = service.Activity().GetVersion();
        const bool inUse = service.GetServerStatus().clients > 0 || service.HasPendingCall() || activityVersion != _activityVersion;
        if (inUse || !_idleSince) {
            _idleSince = now;
            _activityVersion = activityVersion;
            return false;
        }
        return now - *_idleSince >= _limit;
    }

}  // namespace BECore
