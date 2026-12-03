#include "RoomTicket.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Utils/Base64.h>
#include <BECore/Utils/Sha256.h>
#include <Rooms/RoomCode.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomLimits.h>

namespace BECore {

    namespace {

        constexpr StringView kTicketPrefix = "bt1";
        constexpr char kPartSeparator = '.';

        struct ClaimKeys {
            StringView account = "a";
            StringView nonce = "n";
            StringView expires = "x";
        };
        constexpr ClaimKeys kClaimKeys;

        static_assert(RoomLimits::kAccountIdLength == RoomLimits::kTokenLength, "IsWellFormedToken judges the ids of a ticket too");

        [[nodiscard]] Span<const uint8_t> BytesOf(StringView text) {
            return Span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size());
        }

        /// The last part of a ticket for the text before its last separator
        [[nodiscard]] String SignatureOf(StringView secret, StringView signedText) {
            const Sha256Digest mac = HmacSha256(BytesOf(secret), BytesOf(signedText));
            return Base64UrlEncode(Span<const uint8_t>(mac.data(), mac.size()));
        }

        /// The middle part of a ticket whose signature holds: even so, nothing in it is taken on trust
        [[nodiscard]] Optional<RoomTicketClaims> ReadClaims(StringView encoded) {
            Vector<uint8_t> bytes;
            if (!Base64UrlDecode(encoded, bytes)) {
                return std::nullopt;
            }
            const StringView text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            // The JSON lexer would ignore what follows a NUL byte
            if (text.find('\0') != StringView::npos) {
                return std::nullopt;
            }
            JsonTape tape;
            if (!tape.Parse(text)) {
                return std::nullopt;
            }
            const JsonView root(tape, 0);
            Optional<String> account = GetParamString(root, kClaimKeys.account);
            Optional<String> nonce = GetParamString(root, kClaimKeys.nonce);
            const Optional<int64_t> expires = GetParamInt(root, kClaimKeys.expires);
            if (!account || !IsWellFormedToken(*account) || !nonce || !IsWellFormedToken(*nonce) || !expires) {
                return std::nullopt;
            }
            return RoomTicketClaims{std::move(*account), std::move(*nonce), *expires};
        }

        [[nodiscard]] std::unexpected<ControlError> Refuse(StringView code, StringView message) {
            return std::unexpected(MakeControlError(code, String(message)));
        }

        [[nodiscard]] std::unexpected<ControlError> BadTicket() {
            return Refuse(RoomErrors::kBadTicket, "The ticket is not valid");
        }

    }  // namespace

    String MakeRoomTicket(StringView secret, const RoomTicketClaims& claims) {
        String payload;
        JsonWriter writer(payload);
        writer.BeginObject();
        writer.Member(kClaimKeys.account, StringView(claims.account));
        writer.Member(kClaimKeys.nonce, StringView(claims.nonce));
        writer.Member(kClaimKeys.expires, claims.expires);
        writer.EndObject();

        String ticket(kTicketPrefix);
        ticket.push_back(kPartSeparator);
        ticket += Base64UrlEncode(BytesOf(payload));
        const String signature = SignatureOf(secret, ticket);
        ticket.push_back(kPartSeparator);
        ticket += signature;
        return ticket;
    }

    RoomTicketVerifier::RoomTicketVerifier(String secret, MoveOnlyFunction<int64_t()> unixSeconds) : _secret(std::move(secret)), _unixSeconds(std::move(unixSeconds)) {
        ASSERT(_secret.size() >= RoomLimits::kMinTicketSecretBytes, "the ticket secret is too short");
    }

    std::expected<RoomTicketClaims, ControlError> RoomTicketVerifier::Check(StringView ticket) {
        // A weak secret fails closed also where the assertion is compiled out: with an empty one anybody could sign
        if (_secret.size() < RoomLimits::kMinTicketSecretBytes || ticket.size() > RoomLimits::kMaxTicketBytes) {
            return BadTicket();
        }

        const size_t first = ticket.find(kPartSeparator);
        const size_t last = ticket.rfind(kPartSeparator);
        if (first == StringView::npos || first == last || ticket.find(kPartSeparator, first + 1) != last || ticket.substr(0, first) != kTicketPrefix) {
            return BadTicket();
        }

        // The texts are compared, not the decoded bytes, so only the one canonical spelling of a signature passes
        const String expected = SignatureOf(_secret, ticket.substr(0, last));
        if (!ConstantTimeEquals(BytesOf(expected), BytesOf(ticket.substr(last + 1)))) {
            return BadTicket();
        }

        Optional<RoomTicketClaims> claims = ReadClaims(ticket.substr(first + 1, last - first - 1));
        if (!claims) {
            return BadTicket();
        }

        const int64_t now = _unixSeconds();
        if (claims->expires <= now) {
            return Refuse(RoomErrors::kTicketExpired, "The ticket has expired");
        }
        if (claims->expires > now + RoomLimits::kMaxTicketLifetime.count()) {
            return BadTicket();
        }
        ForgetExpired(now);
        if (_redeemed.contains(claims->nonce)) {
            return Refuse(RoomErrors::kTicketUsed, "The ticket was used already");
        }
        // A new ticket could not be remembered, so it cannot be admitted once
        if (_redeemed.size() >= RoomLimits::kMaxUsedTickets) {
            return Refuse(RoomErrors::kRateLimited, "Too many tickets are in use; try again later");
        }
        return std::move(*claims);
    }

    void RoomTicketVerifier::Redeem(const RoomTicketClaims& claims) {
        _redeemed[claims.nonce] = claims.expires;
        _nextExpiry = std::min(_nextExpiry, claims.expires);
    }

    void RoomTicketVerifier::ForgetExpired(int64_t now) {
        if (now < _nextExpiry) {
            return;
        }
        _nextExpiry = kNever;
        for (auto it = _redeemed.begin(); it != _redeemed.end();) {
            if (it->second <= now) {
                it = _redeemed.erase(it);
            } else {
                _nextExpiry = std::min(_nextExpiry, it->second);
                ++it;
            }
        }
    }

}  // namespace BECore
