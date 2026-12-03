#include <BECore/Format/Format.h>
#include <BECore/Rooms/RoomTestTickets.h>
#include <BECore/Utils/Base64.h>
#include <BECore/Utils/Sha256.h>
#include <Common/AssertBridge.h>
#include <Common/Printers.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomLimits.h>
#include <Rooms/RoomTicket.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr int64_t kNow = 1700000000;
        constexpr StringView kNonce = "ffeeddccbbaa99887766554433221100";
        // Computed with Python's hmac. The page's tests (tools/web/tests/test_ticket.py) hold the same ticket of the same claims: change both together
        constexpr StringView kPinnedTicket =
            "bt1.eyJhIjoiMDAxMTIyMzM0NDU1NjY3Nzg4OTlhYWJiY2NkZGVlZmYiLCJuIjoiZmZlZWRkY2NiYmFhOTk4ODc3NjY1NTQ0MzMyMjExMDAiLCJ4IjoxNzAwMDAwMTIwfQ.NgzycbPF5xw1ybNp2iChqb4ZkFMuaX3mL2URBQcAwWw";
        constexpr int64_t kPinnedExpiry = 1700000120;

        RoomTicketVerifier MakeVerifier(const int64_t& now) {
            return RoomTicketVerifier(String(kTestTicketSecret), [&now] { return now; });
        }

        /// The code @p verifier refuses @p ticket with; empty when it admits it
        String RefusalOf(RoomTicketVerifier& verifier, StringView ticket) {
            const auto claims = verifier.Check(ticket);
            return claims ? String() : claims.error().code;
        }

        Span<const uint8_t> BytesOf(StringView text) {
            return Span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size());
        }

        String Signature(StringView text, StringView secret = kTestTicketSecret) {
            const Sha256Digest mac = HmacSha256(BytesOf(secret), BytesOf(text));
            return Base64UrlEncode(Span<const uint8_t>(mac.data(), mac.size()));
        }

        /// A properly signed text around any payload, whatever it says
        String Signed(StringView payload, StringView prefix = "bt1") {
            const String head = Format("{}.{}", prefix, Base64UrlEncode(BytesOf(payload)));
            return Format("{}.{}", head, Signature(head));
        }

        String Payload(StringView account, StringView nonce, StringView expires) {
            return Format(R"({{"a":"{}","n":"{}","x":{}}})", account, nonce, expires);
        }

        String TicketExpiring(int64_t expires) {
            return MakeTestTicket(kTestAccount, expires);
        }

    }  // namespace

    TEST(RoomTicketTest, TheTicketSharedWithThePage) {
        const int64_t now = kNow;
        RoomTicketVerifier verifier = MakeVerifier(now);

        EXPECT_EQ(MakeRoomTicket(kTestTicketSecret, RoomTicketClaims{String(kTestAccount), String(kNonce), kPinnedExpiry}), String(kPinnedTicket));
        const auto claims = verifier.Check(kPinnedTicket);
        ASSERT_TRUE(claims.has_value());
        EXPECT_EQ(claims->account, String(kTestAccount));
        EXPECT_EQ(claims->nonce, String(kNonce));
        EXPECT_EQ(claims->expires, kPinnedExpiry);
    }

    TEST(RoomTicketTest, AChangedCharacterAnywhereIsRefused) {
        const int64_t now = kNow;
        RoomTicketVerifier verifier = MakeVerifier(now);

        for (size_t i = 0; i < kPinnedTicket.size(); ++i) {
            String changed(kPinnedTicket);
            changed[i] = changed[i] == 'A' ? 'B' : 'A';
            EXPECT_EQ(RefusalOf(verifier, changed), String(RoomErrors::kBadTicket)) << i;
        }
    }

    TEST(RoomTicketTest, OtherShapesAndOtherSignersAreRefused) {
        const int64_t now = kNow;
        RoomTicketVerifier verifier = MakeVerifier(now);
        const String payload = Payload(kTestAccount, kNonce, "1700000120");
        const String encoded = Base64UrlEncode(BytesOf(payload));
        const String padded = Format("bt1.{}=", encoded);

        const String refused[] = {
            MakeRoomTicket("another secret of thirty-two byte", RoomTicketClaims{String(kTestAccount), String(kNonce), kPinnedExpiry}),
            Signed(payload, "bt2"),
            // The shape of the page's session cookie, `<data>.<mac>`: a cookie must not pass for a ticket even under one secret
            Format("{}.{}", encoded, Signature(encoded)),
            Format("{}.more", kPinnedTicket),
            Format("{}.", kPinnedTicket),
            Format("{}=", kPinnedTicket),
            Format("{}.{}", padded, Signature(padded)),
            String(),
            String("bt1"),
            String("bt1."),
            String(".."),
            String("bt1.."),
        };
        for (const String& ticket : refused) {
            EXPECT_EQ(RefusalOf(verifier, ticket), String(RoomErrors::kBadTicket)) << ticket.c_str();
        }
    }

    TEST(RoomTicketTest, ATicketIsBoundedInLength) {
        const int64_t now = kNow;
        RoomTicketVerifier verifier = MakeVerifier(now);
        const auto ticketOfPayloadBytes = [](size_t bytes) {
            const auto withFiller = [](size_t filler) { return Format(R"({{"a":"{}","n":"{}","x":1700000120,"f":"{}"}})", kTestAccount, kNonce, String(filler, 'f')); };
            return Signed(withFiller(bytes - withFiller(0).size()));
        };
        const String longest = ticketOfPayloadBytes(348);
        const String tooLong = ticketOfPayloadBytes(349);
        ASSERT_EQ(longest.size(), RoomLimits::kMaxTicketBytes);
        ASSERT_GT(tooLong.size(), RoomLimits::kMaxTicketBytes);

        EXPECT_EQ(RefusalOf(verifier, longest), String());
        EXPECT_EQ(RefusalOf(verifier, tooLong), String(RoomErrors::kBadTicket));
    }

    TEST(RoomTicketTest, ASignedPayloadIsStillChecked) {
        const int64_t now = kNow;
        RoomTicketVerifier verifier = MakeVerifier(now);
        const String valid = Payload(kTestAccount, kNonce, "1700000120");
        String behindNul = valid;
        behindNul.push_back('\0');
        behindNul += "junk";

        const String payloads[] = {
            String(),
            String("not JSON"),
            String("[]"),
            String("\"text\""),
            String("{}"),
            Format("{} {}", valid, valid),
            behindNul,
            Format(R"({{"n":"{}","x":1700000120}})", kNonce),
            Format(R"({{"a":"{}","x":1700000120}})", kTestAccount),
            Format(R"({{"a":"{}","n":"{}"}})", kTestAccount, kNonce),
            Format(R"({{"a":7,"n":"{}","x":1700000120}})", kNonce),
            Format(R"({{"a":"{}","n":null,"x":1700000120}})", kTestAccount),
            Payload(kTestAccount, kNonce, "\"1700000120\""),
            Payload(kTestAccount, kNonce, "1700000120.5"),
            Payload(kTestAccount, kNonce, "true"),
            Payload(kTestAccount, kNonce, "99999999999999999999"),
            Payload(kTestAccount.substr(1), kNonce, "1700000120"),
            Payload(Format("{}0", kTestAccount), kNonce, "1700000120"),
            Payload("00112233445566778899AABBCCDDEEFF", kNonce, "1700000120"),
            Payload("0011223344556677889 aabbccddeeff", kNonce, "1700000120"),
            Payload(kTestAccount, kNonce.substr(1), "1700000120"),
            Payload(kTestAccount, "FFEEDDCCBBAA99887766554433221100", "1700000120"),
        };
        for (const String& payload : payloads) {
            EXPECT_EQ(RefusalOf(verifier, Signed(payload)), String(RoomErrors::kBadTicket)) << payload.c_str();
        }
    }

    TEST(RoomTicketTest, MembersMayComeInAnyOrderWithOthersBesideThem) {
        const int64_t now = kNow;
        RoomTicketVerifier verifier = MakeVerifier(now);

        const auto claims = verifier.Check(Signed(Format(R"({{ "x": 1700000120, "later": {{"a": 1}}, "n": "{}", "a": "{}" }})", kNonce, kTestAccount)));

        ASSERT_TRUE(claims.has_value());
        EXPECT_EQ(claims->account, String(kTestAccount));
        EXPECT_EQ(claims->nonce, String(kNonce));
    }

    TEST(RoomTicketTest, ExpiryAndTheLongestLifetime) {
        const int64_t now = kNow;
        RoomTicketVerifier verifier = MakeVerifier(now);
        const int64_t longest = RoomLimits::kMaxTicketLifetime.count();

        EXPECT_EQ(RefusalOf(verifier, TicketExpiring(-1)), String(RoomErrors::kTicketExpired));
        EXPECT_EQ(RefusalOf(verifier, TicketExpiring(kNow)), String(RoomErrors::kTicketExpired));
        EXPECT_EQ(RefusalOf(verifier, TicketExpiring(kNow + 1)), String());
        EXPECT_EQ(RefusalOf(verifier, TicketExpiring(kNow + longest)), String());
        EXPECT_EQ(RefusalOf(verifier, TicketExpiring(kNow + longest + 1)), String(RoomErrors::kBadTicket));
        // What an unauthenticated text says is not looked at
        EXPECT_EQ(RefusalOf(verifier, MakeRoomTicket("another secret of thirty-two byte", RoomTicketClaims{String(kTestAccount), String(kNonce), kNow - 1})), String(RoomErrors::kBadTicket));
    }

    TEST(RoomTicketTest, ARedeemedNonceAdmitsNobodyAgain) {
        int64_t now = kNow;
        RoomTicketVerifier verifier = MakeVerifier(now);
        const String ticket = MakeRoomTicket(kTestTicketSecret, RoomTicketClaims{String(kTestAccount), String(kNonce), kPinnedExpiry});
        ASSERT_EQ(RefusalOf(verifier, ticket), String());

        const auto claims = verifier.Check(ticket);
        ASSERT_TRUE(claims.has_value());
        verifier.Redeem(*claims);

        EXPECT_EQ(RefusalOf(verifier, ticket), String(RoomErrors::kTicketUsed));
        EXPECT_EQ(RefusalOf(verifier, MakeRoomTicket(kTestTicketSecret, RoomTicketClaims{String(kOtherTestAccount), String(kNonce), kPinnedExpiry + 100})), String(RoomErrors::kTicketUsed));
        EXPECT_EQ(RefusalOf(verifier, TicketExpiring(kPinnedExpiry)), String());
        now = kPinnedExpiry - 1;
        EXPECT_EQ(RefusalOf(verifier, ticket), String(RoomErrors::kTicketUsed));
        now = kPinnedExpiry;
        EXPECT_EQ(RefusalOf(verifier, ticket), String(RoomErrors::kTicketExpired));
    }

    TEST(RoomTicketTest, AFullSetAdmitsNothingUntilRedeemedTicketsExpire) {
        int64_t now = kNow;
        RoomTicketVerifier verifier = MakeVerifier(now);
        constexpr uint64_t kFirstNonce = uint64_t{1} << 40;  // apart from the nonces of MakeTestTicket
        const auto claimsOf = [](size_t index) {
            // Two expiries, so that room appears in two steps
            return RoomTicketClaims{String(kTestAccount), Format("{:032x}", kFirstNonce + index), kNow + (index == 0 ? 10 : 100)};
        };
        for (size_t i = 0; i + 1 < RoomLimits::kMaxUsedTickets; ++i) {
            verifier.Redeem(claimsOf(i));
        }
        EXPECT_EQ(RefusalOf(verifier, TicketExpiring(kNow + 200)), String());
        verifier.Redeem(claimsOf(RoomLimits::kMaxUsedTickets - 1));

        EXPECT_EQ(RefusalOf(verifier, TicketExpiring(kNow + 200)), String(RoomErrors::kRateLimited));
        EXPECT_EQ(RefusalOf(verifier, MakeRoomTicket(kTestTicketSecret, claimsOf(1))), String(RoomErrors::kTicketUsed));

        now = kNow + 10;
        EXPECT_EQ(RefusalOf(verifier, TicketExpiring(kNow + 200)), String());
        verifier.Redeem(claimsOf(RoomLimits::kMaxUsedTickets));
        EXPECT_EQ(RefusalOf(verifier, TicketExpiring(kNow + 200)), String(RoomErrors::kRateLimited));

        now = kNow + 100;
        EXPECT_EQ(RefusalOf(verifier, TicketExpiring(kNow + 200)), String());
    }

    TEST(RoomTicketTest, AVerifierWithoutAProperSecretAdmitsNothing) {
        const AssertBridge::Capture capture;
        RoomTicketVerifier verifier(String(), [] { return kNow; });

        EXPECT_EQ(RefusalOf(verifier, MakeRoomTicket("", RoomTicketClaims{String(kTestAccount), String(kNonce), kPinnedExpiry})), String(RoomErrors::kBadTicket));
    }

}  // namespace BECore::Tests
