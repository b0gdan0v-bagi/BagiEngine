#pragma once

#include <BECore/Types/Types.h>
#include <chrono>
#include <cstdint>

namespace BECore {

    class ControlService;

    /**
     * @brief Says when a program nobody has used for its limit should quit (`--idle-exit`).
     *
     * In use is: a client is connected (ControlServerStatus::clients), a deferred call is pending (a `--replay` has no connection), a ControlJob
     * runs, or since the last Update() a call was answered (an MCP agent is a local client that may only read) or the activity journal moved
     * (a connection that came and went in between). Main thread only.
     */
    class ControlIdleExit {
    public:
        /// No limit: Update() never says to quit
        ControlIdleExit() = default;
        /// @p limit 0 is no limit
        explicit ControlIdleExit(std::chrono::seconds limit) : _limit(limit) {}

        /// True once @p service has not been in use for the limit; the time starts at the first call. Allocates nothing
        [[nodiscard]] bool Update(const ControlService& service, std::chrono::steady_clock::time_point now);

        [[nodiscard]] std::chrono::seconds GetLimit() const {
            return _limit;
        }

    private:
        std::chrono::seconds _limit{0};
        Optional<std::chrono::steady_clock::time_point> _idleSince;
        uint64_t _activityVersion = 0;
        uint64_t _answeredCalls = 0;
    };

}  // namespace BECore
