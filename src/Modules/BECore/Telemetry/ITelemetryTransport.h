#pragma once

#include <BECore/Telemetry/TelemetryPiece.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// Where a post stands. Sent and Refused are final for the piece, except a deletion request, which only Sent ends; after Retry
    /// the same bytes are posted again later.
    CORE_ENUM(TelemetryPostResult, uint8_t, Pending, Sent, Retry, Refused)

    /// What an HTTP answer means for a posted piece; a status of 0 is no answer
    [[nodiscard]] constexpr TelemetryPostResult TelemetryPostResultForHttp(int status) {
        constexpr int kNoAnswer = 0;
        constexpr int kFirstSuccess = 200;
        constexpr int kEndOfSuccess = 300;
        constexpr int kEndOfRedirect = 400;
        constexpr int kUnauthorized = 401;
        constexpr int kForbidden = 403;
        constexpr int kNotFound = 404;
        constexpr int kTooManyRequests = 429;
        constexpr int kFirstServerError = 500;
        constexpr int kEndOfServerError = 600;
        if (status >= kFirstSuccess && status < kEndOfSuccess) {
            return TelemetryPostResult::Sent;
        }
        // A redirect, a sign-in that ran out, a key that is being changed or a receiver that is not deployed yet must not destroy
        // what waits
        const bool redirected = status >= kEndOfSuccess && status < kEndOfRedirect;
        const bool notYet = redirected || status == kUnauthorized || status == kForbidden || status == kNotFound || status == kTooManyRequests;
        if (status == kNoAnswer || notYet || (status >= kFirstServerError && status < kEndOfServerError)) {
            return TelemetryPostResult::Retry;
        }
        return TelemetryPostResult::Refused;
    }

    /// Takes the pieces of Telemetry to a receiver, one at a time. Main thread only; neither call may block.
    class ITelemetryTransport {
    public:
        virtual ~ITelemetryTransport() = default;

        /// Starts posting (stream, index, bytes). @p piece is valid only during the call. A post started before whose end was not read is given up.
        virtual void Start(const TelemetryPiece& piece) = 0;

        /// The state of the last Start()
        [[nodiscard]] virtual TelemetryPostResult Poll() = 0;
    };

}  // namespace BECore
