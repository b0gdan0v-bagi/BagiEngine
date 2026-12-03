#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// Where a RoomPageTicket stands. None: there is no ticket to be had (nothing was asked, the page gave none, or this build has no page)
    CORE_ENUM(RoomPageTicketStatus, uint8_t, None, Pending, Ready)

    /// The longest answer of the page that is read
    inline constexpr size_t kMaxPageTicketAnswerBytes = 2048;

    /// A request the page has not answered by then is given up
    inline constexpr std::chrono::milliseconds kPageTicketTimeLimit{5000};

    /// The ticket in the page's answer to `GET /ticket` (`tools/web/ACCESS.md`), whatever the bytes of @p answer: nothing for a text over
    /// kMaxPageTicketAnswerBytes, one that is not a JSON object, or one without a string `ticket` of 1 to RoomLimits::kMaxTicketBytes bytes
    [[nodiscard]] Optional<String> ReadPageTicketAnswer(StringView answer);

    /**
     * @brief Asks the web page that serves the game for an account ticket (`.claude/rules/rooms-accounts.md`), for RoomClient::Host / Join
     *
     * In a browser build Request() starts a `GET /ticket` of the page's own origin, with the visitor's session; every other build has no
     * page and stays None. A ticket is single use and short lived: ask for a new one right before each Host() / Join(), and without one join
     * as a guest. It is a secret: never logged. **Main thread only** (asserted in the browser's debug build).
     */
    class RoomPageTicket {
    public:
        RoomPageTicket() = default;
        ~RoomPageTicket();
        RoomPageTicket(const RoomPageTicket&) = delete;
        RoomPageTicket& operator=(const RoomPageTicket&) = delete;

        /// Forgets the ticket of an earlier request and asks for a new one; does nothing while a request is Pending
        void Request();

        /// The state of the last request; while it is Pending, call this in every frame (it asks a loop that runs on demand for the next one).
        /// Allocates only when an answer arrives
        [[nodiscard]] RoomPageTicketStatus Poll();

        /// The ticket while Poll() says Ready; empty otherwise
        [[nodiscard]] const String& GetTicket() const {
            return _ticket;
        }

    private:
        RoomPageTicketStatus _status = RoomPageTicketStatus::None;
        String _ticket;
        /// The page's number of the request in flight; 0 is none
        int _requestId = 0;
    };

}  // namespace BECore
