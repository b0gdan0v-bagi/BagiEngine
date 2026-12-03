#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>
#include <expected>
#include <limits>

namespace BECore {

    /// What a ticket says (.claude/rules/rooms-accounts.md)
    struct RoomTicketClaims {
        /// The account id, opaque to the room server
        String account;
        /// What makes the ticket single use
        String nonce;
        /// Unix seconds; the ticket is worth nothing from then on
        int64_t expires = 0;
    };

    /// The ticket that says @p claims, signed with @p secret, as the page writes it. The claims are not checked: for tests and tools
    [[nodiscard]] String MakeRoomTicket(StringView secret, const RoomTicketClaims& claims);

    /**
     * @brief Verifies tickets and remembers the redeemed ones
     *
     * The wall clock is injected. Not thread-safe: the caller serializes calls, and calls Redeem() for the claims of a Check() before the next Check(),
     * or one ticket is admitted twice. The redeemed nonces live in this object only.
     */
    class RoomTicketVerifier {
    public:
        /// @p secret is the page's, at least RoomLimits::kMinTicketSecretBytes long (a shorter one admits no ticket)
        RoomTicketVerifier(String secret, MoveOnlyFunction<int64_t()> unixSeconds);

        /**
         * @brief The claims of @p ticket, whatever its bytes; redeems nothing
         *
         * @return `bad_ticket`, `ticket_expired`, `ticket_used`, or `rate_limited` while as many redeemed tickets as are kept have not expired.
         *         No message quotes any part of the ticket.
         */
        [[nodiscard]] std::expected<RoomTicketClaims, ControlError> Check(StringView ticket);

        /// Spends the ticket of @p claims, which Check() gave: until it expires, its nonce is `ticket_used`
        void Redeem(const RoomTicketClaims& claims);

    private:
        static constexpr int64_t kNever = std::numeric_limits<int64_t>::max();

        void ForgetExpired(int64_t now);

        String _secret;
        MoveOnlyFunction<int64_t()> _unixSeconds;
        /// The redeemed nonces and when their tickets expire
        HashMap<String, int64_t> _redeemed;
        /// The earliest expiry in _redeemed, so that a check walks it only when something can be dropped
        int64_t _nextExpiry = kNever;
    };

}  // namespace BECore
