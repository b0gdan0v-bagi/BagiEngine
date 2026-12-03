#include <BECore/Format/Format.h>
#include <Common/Printers.h>
#include <RoomClient/RoomPageTicket.h>
#include <Rooms/RoomLimits.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The page's answer with a ticket of @p length bytes
        String AnswerWithTicketOf(size_t length) {
            return Format(R"({{"ticket":"{}","expires":1700000120}})", String(length, 't'));
        }

    }  // namespace

    TEST(RoomPageTicketTest, TheTicketOfThePagesAnswerIsRead) {
        const Optional<String> ticket = ReadPageTicketAnswer(R"({"ticket":"bt1.claims.signature","expires":1700000120})");
        ASSERT_TRUE(ticket.has_value());
        EXPECT_EQ(*ticket, "bt1.claims.signature");

        const Optional<String> longest = ReadPageTicketAnswer(AnswerWithTicketOf(RoomLimits::kMaxTicketBytes));
        ASSERT_TRUE(longest.has_value());
        EXPECT_EQ(longest->size(), RoomLimits::kMaxTicketBytes);
    }

    TEST(RoomPageTicketTest, AnAnswerWithoutAUsableTicketGivesNone) {
        const String tooLong = AnswerWithTicketOf(RoomLimits::kMaxTicketBytes + 1);
        const String oversize = Format(R"({{"ticket":"t","padding":"{}"}})", String(kMaxPageTicketAnswerBytes, 'p'));
        constexpr char kWithNul[] = "{\"ticket\":\"t\"}\0garbage";
        const StringView answers[] = {
            "",
            "<html>sign in</html>",
            R"({"ticket":"t")",
            R"(["t"])",
            R"("t")",
            R"({"expires":1700000120})",
            R"({"ticket":7})",
            R"({"ticket":""})",
            tooLong,
            oversize,
            StringView(kWithNul, sizeof(kWithNul) - 1),
        };
        for (const StringView answer : answers) {
            EXPECT_FALSE(ReadPageTicketAnswer(answer).has_value()) << String(answer).c_str();
        }
    }

    TEST(RoomPageTicketTest, WithoutAPageARequestIsAnsweredNoneAtOnce) {
        RoomPageTicket page;
        EXPECT_EQ(page.Poll(), RoomPageTicketStatus::None);
        page.Request();
        EXPECT_EQ(page.Poll(), RoomPageTicketStatus::None);
        EXPECT_TRUE(page.GetTicket().empty());
    }

}  // namespace BECore::Tests
