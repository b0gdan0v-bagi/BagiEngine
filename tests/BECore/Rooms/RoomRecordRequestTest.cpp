#include <BECore/Rooms/RecordHub.h>

namespace BECore::Tests {

    // `get_record` and `delete_account` against a hub with records (.claude/rules/rooms-records.md). When a match is settled: RoomMatchRecordTest;
    // the messages: RoomProtocolRecordTest

    namespace {

        constexpr StringView kRecordText = R"({"data":{"finished":0,"left":1,"matches":1},"game":"cards","number":1,"type":"record","v":1})";
        constexpr StringView kEmptyRecordText = R"({"game":"cards","type":"record","v":1})";

        /// Gives @p account a record in `cards`: a match it started and left
        void StoreARecord(RecordHub& hub, StringView account) {
            const ConnectionId id = hub.Host(account);
            hub.harness.Start(id);
            hub.harness.Leave(id);
            hub.Run();
        }

        void GetRecord(RecordHub& hub, ConnectionId id, StringView ticket = {}, StringView game = "cards") {
            hub.harness.Send(id, GetRecordMessage{String(game), String(ticket)});
        }

        void DeleteAccount(RecordHub& hub, ConnectionId id, StringView ticket) {
            hub.harness.Send(id, DeleteAccountMessage{String(ticket)});
        }

        [[nodiscard]] String LastText(RecordHub& hub, ConnectionId id, StringView type) {
            const ReceivedMessage* message = hub.harness.Client(id).Last(type);
            return message ? message->text : String();
        }

        [[nodiscard]] String LastRef(RecordHub& hub, ConnectionId id) {
            const ReceivedMessage* error = hub.harness.Client(id).Last(RoomMessageTypes::kError);
            return error ? error->GetString("ref") : String();
        }

        [[nodiscard]] String StoredData(RecordHub& hub, StringView account) {
            const auto record = hub.store.ReadRecord("cards", account);
            return record ? record->data : String("<error>");
        }

        [[nodiscard]] Vector<bool> Accounts(RecordHub& hub, ConnectionId id) {
            Vector<bool> accounts;
            const ReceivedMessage* message = hub.harness.Client(id).Last(RoomMessageTypes::kLobby);
            const auto parsed = ParseServerMessage(message ? StringView(message->text) : StringView());
            const auto* lobby = parsed ? std::get_if<LobbyMessage>(&*parsed) : nullptr;
            if (!lobby) {
                ADD_FAILURE() << "no lobby";
                return accounts;
            }
            for (const LobbySeat& seat : lobby->seats) {
                accounts.push_back(seat.account);
            }
            return accounts;
        }

    }  // namespace

    TEST(RoomRecordRequestTest, AMemberWithAnAccountAsksForItsOwnRecordWithoutATicket) {
        RecordHub hub;
        StoreARecord(hub, kTestAccount);
        const ConnectionId ann = hub.Host(kTestAccount);
        hub.Run();
        GetRecord(hub, ann);
        ASSERT_EQ(hub.pending.size(), 1u);
        EXPECT_EQ(hub.pending.front().op, RoomRecordOp::Read);
        EXPECT_EQ(hub.pending.front().connection, ann);
        EXPECT_EQ(hub.pending.front().account, String(kTestAccount));
        EXPECT_EQ(hub.harness.Client(ann).Count(RoomMessageTypes::kRecord), 0u);
        hub.Run();
        EXPECT_EQ(LastText(hub, ann, RoomMessageTypes::kRecord), String(kRecordText));
    }

    TEST(RoomRecordRequestTest, ATicketSaysWhoseRecordInARoomAndOutsideAndIsSpent) {
        RecordHub hub;
        StoreARecord(hub, kTestAccount);
        const ConnectionId outside = hub.harness.Connect();
        const String ticket = RecordHub::Ticket(kTestAccount);
        GetRecord(hub, outside, ticket);
        hub.Run();
        EXPECT_EQ(LastText(hub, outside, RoomMessageTypes::kRecord), String(kRecordText));

        // The ticket of another account than the seat's: its record, not the seat's
        const ConnectionId inside = hub.Host(kOtherTestAccount);
        hub.Run();
        GetRecord(hub, inside, RecordHub::Ticket(kTestAccount));
        hub.Run();
        EXPECT_EQ(LastText(hub, inside, RoomMessageTypes::kRecord), String(kRecordText));
        GetRecord(hub, inside);
        hub.Run();
        EXPECT_EQ(LastText(hub, inside, RoomMessageTypes::kRecord), String(kEmptyRecordText));

        const size_t requests = hub.submitted.size();
        GetRecord(hub, outside, ticket);
        EXPECT_EQ(hub.harness.Client(outside).LastErrorCode(), RoomErrors::kTicketUsed);
        DeleteAccount(hub, outside, ticket);
        EXPECT_EQ(hub.harness.Client(outside).LastErrorCode(), RoomErrors::kTicketUsed);
        EXPECT_EQ(hub.submitted.size(), requests);
    }

    TEST(RoomRecordRequestTest, WithoutATicketAGuestAndAConnectionOutsideARoomHaveNoAccount) {
        RecordHub hub;
        const ConnectionId outside = hub.harness.Connect();
        const ConnectionId guest = hub.Host();
        for (const ConnectionId id : {outside, guest}) {
            GetRecord(hub, id);
            EXPECT_EQ(hub.harness.Client(id).LastErrorCode(), RoomErrors::kNoAccount) << id;
            EXPECT_EQ(LastRef(hub, id), "get_record") << id;
        }
        EXPECT_TRUE(hub.submitted.empty());
    }

    TEST(RoomRecordRequestTest, ATicketThatIsNotTakenAsksNothingAndDetachesNobody) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount);
        hub.Run();
        String forged = RecordHub::Ticket(kTestAccount);
        forged.back() = forged.back() == 'A' ? 'B' : 'A';
        const String expired = MakeTestTicket(kTestAccount, RecordHub::kUnixNow);
        const String foreign = MakeRoomTicket("another secret, of another server", RoomTicketClaims{String(kTestAccount), MakeTestNonce(), RecordHub::kUnixNow + RecordHub::kTicketSeconds});
        const size_t requests = hub.submitted.size();
        const ConnectionId stranger = hub.harness.Connect();
        const Pair<String, StringView> refused[] = {{forged, RoomErrors::kBadTicket}, {foreign, RoomErrors::kBadTicket}, {expired, RoomErrors::kTicketExpired}};
        for (const auto& [ticket, code] : refused) {
            hub.harness.Advance(std::chrono::seconds(10));
            GetRecord(hub, stranger, ticket);
            EXPECT_EQ(hub.harness.Client(stranger).LastErrorCode(), code);
            hub.harness.Advance(std::chrono::seconds(10));
            DeleteAccount(hub, stranger, ticket);
            EXPECT_EQ(hub.harness.Client(stranger).LastErrorCode(), code);
            EXPECT_EQ(LastRef(hub, stranger), "delete_account");
            // A member does not fall back on the account of its seat when it shows a bad ticket
            GetRecord(hub, ann, ticket);
            EXPECT_EQ(hub.harness.Client(ann).LastErrorCode(), code);
        }
        EXPECT_EQ(hub.submitted.size(), requests);
        EXPECT_EQ(Accounts(hub, ann), (Vector<bool>{true, false, false, false}));
        EXPECT_FALSE(hub.harness.Client(stranger).closed);
    }

    TEST(RoomRecordRequestTest, ARefusedRequestSpendsNoTicketAndIsNoFailedJoin) {
        RoomHubSettings settings = HubHarness::MakeSettings();
        settings.maxFailedJoinsInRow = 1;
        RecordHub hub(settings);
        const ConnectionId id = hub.harness.Connect();
        const String ticket = RecordHub::Ticket(kTestAccount);
        GetRecord(hub, id, ticket, "nogame");
        EXPECT_EQ(hub.harness.Client(id).LastErrorCode(), RoomErrors::kUnknownGame);
        GetRecord(hub, id, ticket, "plain");
        EXPECT_EQ(hub.harness.Client(id).LastErrorCode(), RoomErrors::kNoRecords);
        // One request at a time, of either kind
        GetRecord(hub, id, RecordHub::Ticket(kOtherTestAccount));
        GetRecord(hub, id, ticket);
        EXPECT_EQ(hub.harness.Client(id).LastErrorCode(), RoomErrors::kRateLimited);
        DeleteAccount(hub, id, ticket);
        EXPECT_EQ(hub.harness.Client(id).LastErrorCode(), RoomErrors::kRateLimited);
        EXPECT_EQ(LastRef(hub, id), "delete_account");
        EXPECT_EQ(hub.submitted.size(), 1u);
        EXPECT_FALSE(hub.harness.Client(id).closed);

        hub.Run();
        GetRecord(hub, id, ticket);
        EXPECT_EQ(hub.submitted.size(), 2u);
    }

    TEST(RoomRecordRequestTest, AConnectionHasABucketOfRecordRequestsOfItsOwn) {
        RecordHub hub;
        const ConnectionId id = hub.Host(kTestAccount);
        hub.Run();
        for (int i = 0; i < RoomLimits::kRecordBurst; ++i) {
            GetRecord(hub, id);
            hub.Run();
        }
        const size_t requests = hub.submitted.size();
        GetRecord(hub, id);
        EXPECT_EQ(hub.harness.Client(id).LastErrorCode(), RoomErrors::kRateLimited);
        EXPECT_EQ(hub.submitted.size(), requests);
        const ConnectionId other = hub.harness.Connect();
        GetRecord(hub, other, RecordHub::Ticket(kTestAccount));
        EXPECT_EQ(hub.submitted.size(), requests + 1);
        hub.harness.Advance(RoomLimits::kRecordRefill);
        GetRecord(hub, id);
        EXPECT_EQ(hub.submitted.size(), requests + 2);
        EXPECT_FALSE(hub.harness.Client(id).closed);
    }

    TEST(RoomRecordRequestTest, AFailedRequestIsStorageUnavailableAndTheNextOneWorks) {
        RecordHub hub;
        const ConnectionId id = hub.harness.Connect();
        GetRecord(hub, id, RecordHub::Ticket(kTestAccount));
        hub.FailOne();
        EXPECT_EQ(hub.harness.Client(id).LastErrorCode(), RoomErrors::kStorageUnavailable);
        EXPECT_EQ(LastRef(hub, id), "get_record");
        DeleteAccount(hub, id, RecordHub::Ticket(kTestAccount));
        hub.FailOne();
        EXPECT_EQ(hub.harness.Client(id).LastErrorCode(), RoomErrors::kStorageUnavailable);
        EXPECT_EQ(LastRef(hub, id), "delete_account");
        EXPECT_EQ(hub.harness.Client(id).Count(RoomMessageTypes::kAccountDeleted), 0u);
        DeleteAccount(hub, id, RecordHub::Ticket(kTestAccount));
        hub.Run();
        EXPECT_EQ(LastText(hub, id, RoomMessageTypes::kAccountDeleted), R"({"type":"account_deleted","v":1})");
    }

    TEST(RoomRecordRequestTest, ADeletionTakesTheAccountOffEverySeatAtOnceAndARunningMatchDoesNotWriteItBack) {
        RecordHub hub;
        StoreARecord(hub, kTestAccount);
        const ConnectionId ann = hub.Host(kTestAccount);
        const ConnectionId bob = hub.Guest(ann, kOtherTestAccount);
        const ConnectionId elsewhere = hub.Host(kTestAccount);
        hub.Run();
        hub.harness.Start(ann);
        ASSERT_EQ(hub.Numbers(bob), (Vector<Optional<int64_t>>{1, {}, {}, {}}));

        const ConnectionId phone = hub.harness.Connect();
        DeleteAccount(hub, phone, RecordHub::Ticket(kTestAccount));
        // At once, before the storage has answered
        EXPECT_EQ(Accounts(hub, bob), (Vector<bool>{false, true, false, false}));
        EXPECT_EQ(Accounts(hub, elsewhere), (Vector<bool>{false, false, false, false}));
        EXPECT_EQ(hub.Numbers(bob), (Vector<Optional<int64_t>>(4)));
        EXPECT_EQ(hub.harness.Client(phone).Count(RoomMessageTypes::kAccountDeleted), 0u);
        GetRecord(hub, ann);
        EXPECT_EQ(hub.harness.Client(ann).LastErrorCode(), RoomErrors::kNoAccount);
        hub.Run();
        EXPECT_EQ(hub.harness.Client(phone).Count(RoomMessageTypes::kAccountDeleted), 1u);
        EXPECT_EQ(hub.harness.Client(ann).Count(RoomMessageTypes::kAccountDeleted), 0u);
        EXPECT_EQ(StoredData(hub, kTestAccount), "");

        // The seat plays on as a guest's
        ASSERT_TRUE(PlayToTheEnd(hub.harness, {ann, bob}));
        const Vector<SeatedMatch> applied = hub.Applied();
        ASSERT_FALSE(applied.empty());
        EXPECT_TRUE(applied.back().seats[0].person);
        EXPECT_EQ(applied.back().seats[0].account, "");
        hub.Run();
        EXPECT_EQ(StoredData(hub, kTestAccount), "");
        EXPECT_NE(StoredData(hub, kOtherTestAccount), "");
        EXPECT_EQ(hub.harness.Client(ann).Count(RoomMessageTypes::kRecord), 0u);
    }

    TEST(RoomRecordRequestTest, ADeletionIsOfTheTicketsAccountAndOfNoOther) {
        RecordHub hub;
        StoreARecord(hub, kTestAccount);
        StoreARecord(hub, kOtherTestAccount);
        const ConnectionId ann = hub.Host(kTestAccount);
        const ConnectionId bob = hub.Guest(ann, kOtherTestAccount);
        hub.Run();
        DeleteAccount(hub, ann, RecordHub::Ticket(kOtherTestAccount));
        hub.Run();
        EXPECT_EQ(Accounts(hub, bob), (Vector<bool>{true, false, false, false}));
        EXPECT_EQ(StoredData(hub, kOtherTestAccount), "");
        EXPECT_NE(StoredData(hub, kTestAccount), "");
        EXPECT_EQ(hub.harness.Client(ann).Count(RoomMessageTypes::kAccountDeleted), 1u);
        EXPECT_EQ(hub.harness.Client(bob).Count(RoomMessageTypes::kAccountDeleted), 0u);
    }

    TEST(RoomRecordRequestTest, AnAnswerForAConnectionThatIsGoneGoesToNobody) {
        RecordHub hub;
        const ConnectionId gone = hub.harness.Connect();
        GetRecord(hub, gone, RecordHub::Ticket(kTestAccount));
        hub.harness.Disconnect(gone);
        const ConnectionId next = hub.harness.Connect();
        GetRecord(hub, next, RecordHub::Ticket(kOtherTestAccount));
        ASSERT_TRUE(hub.RunOne());
        EXPECT_TRUE(hub.harness.Client(gone).received.empty());
        EXPECT_TRUE(hub.harness.Client(next).received.empty());
        hub.Run();
        EXPECT_EQ(hub.harness.Client(next).Count(RoomMessageTypes::kRecord), 1u);
    }

    TEST(RoomRecordRequestTest, NoTextAClientReceivesNamesAnAccountOrATicket) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount);
        const ConnectionId bob = hub.Guest(ann, kOtherTestAccount);
        hub.Run();
        hub.harness.Start(ann);
        ASSERT_TRUE(PlayToTheEnd(hub.harness, {ann, bob}));
        hub.Run();
        const String ticket = RecordHub::Ticket(kTestAccount);
        GetRecord(hub, bob, ticket);
        hub.Run();
        GetRecord(hub, bob, ticket);
        DeleteAccount(hub, ann, RecordHub::Ticket(kTestAccount));
        hub.FailOne();
        for (const auto& [id, client] : hub.harness.Clients()) {
            for (const StringView secret : {kTestAccount, kOtherTestAccount, StringView(ticket)}) {
                EXPECT_EQ(CountTextsContaining(client, String(secret)), 0u) << id;
            }
            EXPECT_EQ(CountTextsContaining(client, "bt1."), 0u) << id;
        }
    }

}  // namespace BECore::Tests
