#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <Rooms/RoomTicket.h>
#include <atomic>
#include <cstdint>

namespace BECore::Tests {

    inline constexpr StringView kTestTicketSecret = "0123456789abcdef0123456789abcdef";
    inline constexpr StringView kTestAccount = "00112233445566778899aabbccddeeff";
    inline constexpr StringView kOtherTestAccount = "a1b2c3d4e5f60718293a4b5c6d7e8f90";

    /// A nonce that no earlier call of this process gave
    inline String MakeTestNonce() {
        static std::atomic<uint64_t> next{1};
        return Format("{:032x}", next.fetch_add(1));
    }

    /// A ticket of @p account under kTestTicketSecret with a nonce of its own, good until @p expires (unix seconds)
    inline String MakeTestTicket(StringView account, int64_t expires) {
        return MakeRoomTicket(kTestTicketSecret, RoomTicketClaims{String(account), MakeTestNonce(), expires});
    }

}  // namespace BECore::Tests
