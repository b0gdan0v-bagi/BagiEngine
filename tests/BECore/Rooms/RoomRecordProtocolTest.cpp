#include <BECore/Rooms/RoomTestTickets.h>
#include <BECore/Rooms/TestClient.h>
#include <Common/Printers.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomProtocol.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTicket = "bt1.payload.signature";

        String ClientRefusal(StringView text) {
            const auto parsed = ParseClientMessage(text);
            return parsed ? String("<ok>") : parsed.error().code;
        }

        String ServerRefusal(StringView text) {
            const auto parsed = ParseServerMessage(text);
            return parsed ? String("<ok>") : parsed.error().code;
        }

        Optional<RecordMessage> ReadRecordText(StringView text) {
            auto parsed = ParseServerMessage(text);
            auto* record = parsed ? std::get_if<RecordMessage>(&*parsed) : nullptr;
            return record ? Optional<RecordMessage>(std::move(*record)) : std::nullopt;
        }

        LobbySnapshot MakeAccountLobby(Optional<int64_t> number) {
            LobbySnapshot lobby;
            lobby.room = "ABCDE";
            lobby.game = "cards";
            lobby.hostSeat = 0;
            lobby.seats = {LobbySeat{0, SeatKind::Human, "Ann", true, true, number}, LobbySeat{1, SeatKind::Empty}};
            return lobby;
        }

    }  // namespace

    TEST(RoomProtocolRecordTest, TheRequestsAreWrittenWithTheirKeysInOrderAndReadBack) {
        EXPECT_EQ(SerializeClientMessage(GetRecordMessage{"cards", String()}), R"({"game":"cards","type":"get_record","v":1})");
        EXPECT_EQ(SerializeClientMessage(GetRecordMessage{"cards", String(kTicket)}), R"({"game":"cards","ticket":"bt1.payload.signature","type":"get_record","v":1})");
        EXPECT_EQ(SerializeClientMessage(DeleteAccountMessage{String(kTicket)}), R"({"ticket":"bt1.payload.signature","type":"delete_account","v":1})");

        const auto get = ParseClientMessage(R"({"v":1,"type":"get_record","game":"cards","ticket":"bt1.payload.signature","more":1})");
        ASSERT_TRUE(get.has_value());
        const auto* getRecord = std::get_if<GetRecordMessage>(&*get);
        ASSERT_NE(getRecord, nullptr);
        EXPECT_EQ(getRecord->game, "cards");
        EXPECT_EQ(getRecord->ticket, kTicket);

        const auto remove = ParseClientMessage(R"({"v":1,"type":"delete_account","ticket":"bt1.payload.signature"})");
        ASSERT_TRUE(remove.has_value());
        ASSERT_NE(std::get_if<DeleteAccountMessage>(&*remove), nullptr);
        EXPECT_EQ(std::get<DeleteAccountMessage>(*remove).ticket, kTicket);
    }

    TEST(RoomProtocolRecordTest, ARequestWithoutWhatItNeedsOrWithATicketOutOfBoundsIsABadMessage) {
        const String longest(RoomLimits::kMaxTicketBytes, 't');
        EXPECT_EQ(ClientRefusal(Format(R"({{"v":1,"type":"delete_account","ticket":"{}"}})", longest)), "<ok>");
        const Vector<String> bad = {
            R"({"v":1,"type":"get_record"})",
            R"({"v":1,"type":"get_record","game":""})",
            Format(R"({{"v":1,"type":"get_record","game":"{}"}})", String(RoomLimits::kMaxGameNameBytes + 1, 'g')),
            R"({"v":1,"type":"get_record","game":5})",
            R"({"v":1,"type":"get_record","game":"cards","ticket":""})",
            R"({"v":1,"type":"get_record","game":"cards","ticket":null})",
            Format(R"({{"v":1,"type":"get_record","game":"cards","ticket":"{}t"}})", longest),
            R"({"v":1,"type":"delete_account"})",
            R"({"v":1,"type":"delete_account","ticket":""})",
            R"({"v":1,"type":"delete_account","ticket":7})",
            Format(R"({{"v":1,"type":"delete_account","ticket":"{}t"}})", longest),
        };
        for (const String& text : bad) {
            EXPECT_EQ(ClientRefusal(text), RoomErrors::kBadMessage) << text.c_str();
        }
    }

    TEST(RoomProtocolRecordTest, ARecordCarriesOnlyWhatItHas) {
        EXPECT_EQ(MakeRecordMessage("cards", SeatedRecord{}), R"({"game":"cards","type":"record","v":1})");
        EXPECT_EQ(MakeRecordMessage("cards", SeatedRecord{R"({"matches":3})", 1500}), R"({"data":{"matches":3},"game":"cards","number":1500,"type":"record","v":1})");
        EXPECT_EQ(MakeRecordMessage("cards", SeatedRecord{R"({})", std::nullopt}), R"({"data":{},"game":"cards","type":"record","v":1})");
        EXPECT_EQ(MakeRecordMessage("cards", SeatedRecord{String(), 0}), R"({"game":"cards","number":0,"type":"record","v":1})");
        EXPECT_EQ(MakeAccountDeletedMessage(), R"({"type":"account_deleted","v":1})");
        const auto deleted = ParseServerMessage(MakeAccountDeletedMessage());
        ASSERT_TRUE(deleted.has_value());
        EXPECT_TRUE(std::holds_alternative<AccountDeletedMessage>(*deleted));
        EXPECT_EQ(GetServerMessageType(*deleted), "account_deleted");
    }

    TEST(RoomProtocolRecordTest, TheClientReadsARecordAndKeepsItsDataAsCompactText) {
        const auto read = ReadRecordText(R"({"v":1,"type":"record","game":"cards","number":-4,"data": { "a" : [1, 2] }})");
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(read->game, "cards");
        EXPECT_EQ(read->record.number, Optional<int64_t>(-4));
        EXPECT_EQ(read->record.data, R"({"a":[1,2]})");

        const auto none = ReadRecordText(R"({"v":1,"type":"record","game":"cards"})");
        ASSERT_TRUE(none.has_value());
        EXPECT_FALSE(none->record.number.has_value());
        EXPECT_TRUE(none->record.data.empty());
    }

    TEST(RoomProtocolRecordTest, ANumberKeepsTheWholeRangeOfASignedInteger) {
        for (const int64_t number : {std::numeric_limits<int64_t>::min(), std::numeric_limits<int64_t>::max()}) {
            const auto record = ReadRecordText(MakeRecordMessage("cards", SeatedRecord{String(), number}));
            ASSERT_TRUE(record.has_value());
            EXPECT_EQ(record->record.number, Optional<int64_t>(number));

            const auto lobby = ParseServerMessage(MakeLobbyMessage(MakeAccountLobby(number)));
            ASSERT_TRUE(lobby.has_value());
            ASSERT_NE(std::get_if<LobbyMessage>(&*lobby), nullptr);
            EXPECT_EQ(std::get<LobbyMessage>(*lobby).seats[0].number, Optional<int64_t>(number));
        }
    }

    TEST(RoomProtocolRecordTest, ANumberOrDataOfAnotherTypeIsABadMessage) {
        for (const StringView value : {R"("5")", "1.5", "true", "null", "{}", "9223372036854775808", "-9223372036854775809"}) {
            EXPECT_EQ(ServerRefusal(Format(R"({{"v":1,"type":"record","game":"cards","number":{}}})", value)), RoomErrors::kBadMessage) << value.data();
            EXPECT_EQ(ServerRefusal(Format(
                          R"({{"v":1,"type":"lobby","room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[{{"seat":0,"kind":"human","name":"Ann","connected":true,"number":{}}}]}})", value)),
                      RoomErrors::kBadMessage)
                << value.data();
        }
        for (const StringView value : {R"("{}")", "1", "[]", "null", "false"}) {
            EXPECT_EQ(ServerRefusal(Format(R"({{"v":1,"type":"record","game":"cards","data":{}}})", value)), RoomErrors::kBadMessage) << value.data();
        }
        EXPECT_EQ(ServerRefusal(R"({"v":1,"type":"record"})"), RoomErrors::kBadMessage);
    }

    TEST(RoomProtocolRecordTest, ALobbyNamesTheNumberOfAHumanOnlyWhenItIsKnown) {
        EXPECT_EQ(
            MakeLobbyMessage(MakeAccountLobby(std::nullopt)),
            R"({"game":"cards","host":0,"phase":"lobby","room":"ABCDE","seats":[{"account":true,"connected":true,"kind":"human","name":"Ann","seat":0},{"kind":"empty","seat":1}],"type":"lobby","v":1})");
        LobbySnapshot lobby = MakeAccountLobby(1500);
        lobby.seats[1].number = 7;  // not a human: neither written nor read
        EXPECT_EQ(
            MakeLobbyMessage(lobby),
            R"({"game":"cards","host":0,"phase":"lobby","room":"ABCDE","seats":[{"account":true,"connected":true,"kind":"human","name":"Ann","number":1500,"seat":0},{"kind":"empty","seat":1}],"type":"lobby","v":1})");
        const auto parsed = ParseServerMessage(R"({"v":1,"type":"lobby","room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[{"seat":0,"kind":"computer","number":"x"}]})");
        ASSERT_TRUE(parsed.has_value());
        ASSERT_NE(std::get_if<LobbyMessage>(&*parsed), nullptr);
        EXPECT_FALSE(std::get<LobbyMessage>(*parsed).seats[0].number.has_value());
    }

    TEST(RoomProtocolRecordTest, AHubWithoutRecordsRefusesBothRequestsAndSpendsNoTicket) {
        constexpr int64_t kUnixNow = 1700000000;
        HubHarness harness;
        harness.Hub().EnableAccounts(RoomTicketVerifier(String(kTestTicketSecret), [] { return kUnixNow; }));
        const ConnectionId id = harness.Connect();
        const String ticket = MakeTestTicket(kTestAccount, kUnixNow + 60);

        harness.Send(id, GetRecordMessage{"no such game", ticket});
        EXPECT_EQ(harness.Client(id).LastErrorCode(), RoomErrors::kUnknownGame);
        harness.Send(id, GetRecordMessage{"fake", ticket});
        EXPECT_EQ(harness.Client(id).LastErrorCode(), RoomErrors::kNoRecords);
        EXPECT_EQ(harness.Client(id).Last(RoomMessageTypes::kError)->GetString("ref"), "get_record");
        harness.Send(id, DeleteAccountMessage{ticket});
        EXPECT_EQ(harness.Client(id).LastErrorCode(), RoomErrors::kNoRecords);
        EXPECT_EQ(harness.Client(id).Last(RoomMessageTypes::kError)->GetString("ref"), "delete_account");

        CreateRoomMessage create{"fake", "Ann"};
        create.ticket = ticket;
        harness.Send(id, create);
        EXPECT_FALSE(harness.Client(id).roomCode.empty()) << harness.Client(id).LastErrorCode().c_str();
    }

}  // namespace BECore::Tests
