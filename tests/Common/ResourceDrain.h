#pragma once

#include <BECore/Resource/ResourceManager.h>
#include <Common/Wait.h>

namespace BECore::Tests {

    /// Updates @p manager until no request is on the way; false when one still is after the limit
    [[nodiscard]] inline bool Drain(ResourceManager& manager) {
        return WaitUntil([&manager] {
            manager.Update();
            return manager.GetPendingCount() == 0;
        });
    }

}  // namespace BECore::Tests
