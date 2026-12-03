#include <BECore/Rooms/RecordHub.h>
#include <Rooms/RoomCode.h>

namespace BECore::Tests {

    // When a hub with records settles a match and what comes back of it (.claude/rules/rooms-records.md). A client's own requests:
    // RoomRecordRequestTest

    namespace {

        constexpr StringView kThirdAccount = "ffeeddccbbaa99887766554433221100";

        using Numbers = Vector<Optional<int64_t>>;

        [[nodiscard]] Numbers Seats(Optional<int64_t> first = {}, Optional<int64_t> second = {}, Optional<int64_t> third = {}, Optional<int64_t> fourth = {}) {
            return Numbers{first, second, third, fourth};
        }

        void ExpectSeat(const SeatedMatch& match, size_t seat, bool person, StringView account, SeatedSeatEnd end) {
            ASSERT_LT(seat, match.seats.size());
            EXPECT_EQ(match.seats[seat].person, person) << seat;
            EXPECT_EQ(match.seats[seat].account, String(account)) << seat;
            EXPECT_EQ(match.seats[seat].end, end) << seat;
        }

    }  // namespace

    TEST(RoomMatchRecordTest, AFinishedMatchIsAppliedOnceAndComesBackAsPushesAndNumbers) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount);
        const ConnectionId bob = hub.Guest(ann, kOtherTestAccount);
        hub.Run();
        hub.harness.Start(ann);
        EXPECT_TRUE(hub.Applied().empty());
        ASSERT_TRUE(PlayToTheEnd(hub.harness, {ann, bob}));

        const Vector<SeatedMatch> applied = hub.Applied();
        ASSERT_EQ(applied.size(), 1u);
        const SeatedMatch& match = applied[0];
        EXPECT_TRUE(match.finished);
        EXPECT_TRUE(IsWellFormedToken(match.id)) << match.id.c_str();
        EXPECT_EQ(match.result, R"({"plays":12})");
        ASSERT_EQ(match.seats.size(), 4u);
        ExpectSeat(match, 0, true, kTestAccount, SeatedSeatEnd::Present);
        ExpectSeat(match, 1, true, kOtherTestAccount, SeatedSeatEnd::Present);
        ExpectSeat(match, 2, false, "", SeatedSeatEnd::Present);
        ExpectSeat(match, 3, false, "", SeatedSeatEnd::Present);
        EXPECT_EQ(hub.harness.Client(ann).Count(RoomMessageTypes::kRecord), 0u);

        hub.Run();
        for (const ConnectionId id : {ann, bob}) {
            ASSERT_EQ(hub.harness.Client(id).Count(RoomMessageTypes::kRecord), 1u) << id;
            const auto record = hub.LastRecord(id);
            ASSERT_TRUE(record.has_value());
            EXPECT_EQ(record->game, "cards");
            EXPECT_EQ(record->record.number, Optional<int64_t>(1));
            EXPECT_EQ(record->record.data, R"({"finished":1,"left":0,"matches":1})");
            EXPECT_EQ(hub.Numbers(id), Seats(1, 1)) << id;
        }

        // Nothing settles it again: not the ticks of a finished room, not its members leaving, not its end
        hub.harness.Tick(std::chrono::seconds(1));
        hub.harness.Leave(ann);
        hub.harness.Leave(bob);
        EXPECT_EQ(hub.harness.Hub().GetRoomCount(), 0u);
        EXPECT_EQ(hub.Applied().size(), 1u);
    }

    TEST(RoomMatchRecordTest, AFinishedRoomThatTheHubClosesWasSettledBefore) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount);
        hub.harness.Start(ann);
        ASSERT_TRUE(PlayToTheEnd(hub.harness, {ann}));
        hub.harness.Tick(RoomTimings().abandonedTimeout);
        EXPECT_EQ(hub.harness.Hub().GetRoomCount(), 0u);
        EXPECT_EQ(hub.Applied().size(), 1u);
    }

    TEST(RoomMatchRecordTest, TheLastPersonLeavingMidGameSettlesItUnfinishedWithEveryPersonLeft) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount);
        const ConnectionId bob = hub.Guest(ann, kOtherTestAccount);
        hub.harness.Start(ann);
        hub.harness.Leave(ann);
        EXPECT_TRUE(hub.Applied().empty());
        hub.harness.Leave(bob);

        const Vector<SeatedMatch> applied = hub.Applied();
        ASSERT_EQ(applied.size(), 1u);
        EXPECT_FALSE(applied[0].finished);
        EXPECT_EQ(applied[0].result, R"({"plays":0})");
        ExpectSeat(applied[0], 0, true, kTestAccount, SeatedSeatEnd::Left);
        ExpectSeat(applied[0], 1, true, kOtherTestAccount, SeatedSeatEnd::Left);

        // The room is gone when the answer comes: it is stored and nobody is told
        const size_t annTexts = hub.harness.Client(ann).received.size();
        hub.Run();
        EXPECT_EQ(hub.harness.Client(ann).received.size(), annTexts);
        const auto stored = hub.store.ReadRecord("cards", kTestAccount);
        ASSERT_TRUE(stored.has_value());
        EXPECT_EQ(stored->data, R"({"finished":0,"left":1,"matches":1})");
    }

    TEST(RoomMatchRecordTest, AnAbandonedRoomSettlesItWithItsPeopleAway) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount);
        const ConnectionId bob = hub.Guest(ann, kOtherTestAccount);
        hub.harness.Start(ann);
        hub.harness.Disconnect(ann);
        hub.harness.Disconnect(bob);
        EXPECT_TRUE(hub.Applied().empty());
        hub.harness.Tick(RoomTimings().abandonedTimeout);

        EXPECT_EQ(hub.harness.Hub().GetRoomCount(), 0u);
        const Vector<SeatedMatch> applied = hub.Applied();
        ASSERT_EQ(applied.size(), 1u);
        EXPECT_FALSE(applied[0].finished);
        ExpectSeat(applied[0], 0, true, kTestAccount, SeatedSeatEnd::Away);
        ExpectSeat(applied[0], 1, true, kOtherTestAccount, SeatedSeatEnd::Away);
    }

    TEST(RoomMatchRecordTest, SomebodyWhoLeftIsStillInTheMatchThatTheOthersFinish) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount);
        const ConnectionId bob = hub.Guest(ann, kOtherTestAccount);
        hub.harness.Start(ann);
        hub.harness.Leave(ann);
        ASSERT_TRUE(PlayToTheEnd(hub.harness, {bob}));

        const Vector<SeatedMatch> applied = hub.Applied();
        ASSERT_EQ(applied.size(), 1u);
        EXPECT_TRUE(applied[0].finished);
        ExpectSeat(applied[0], 0, true, kTestAccount, SeatedSeatEnd::Left);
        ExpectSeat(applied[0], 1, true, kOtherTestAccount, SeatedSeatEnd::Present);

        hub.Run();
        EXPECT_EQ(hub.harness.Client(ann).Count(RoomMessageTypes::kRecord), 0u);
        EXPECT_EQ(hub.harness.Client(bob).Count(RoomMessageTypes::kRecord), 1u);
    }

    TEST(RoomMatchRecordTest, AtTheEndAMemberIsAwayOrPresentAsItsConnectionIsThen) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount);
        const ConnectionId bob = hub.Guest(ann, kOtherTestAccount);
        const ConnectionId cat = hub.Guest(ann, kThirdAccount);
        hub.harness.Start(ann);
        const String code = hub.harness.Client(ann).roomCode;
        const String bobToken = hub.harness.Client(bob).token;
        const String catToken = hub.harness.Client(cat).token;
        hub.harness.Disconnect(bob);
        hub.harness.Disconnect(cat);
        const ConnectionId catAgain = hub.harness.Connect();
        hub.harness.JoinByToken(catAgain, code, catToken);
        hub.harness.Tick(RoomTimings().reconnectGrace);
        ASSERT_TRUE(PlayToTheEnd(hub.harness, {ann, catAgain}));

        Vector<SeatedMatch> applied = hub.Applied();
        ASSERT_EQ(applied.size(), 1u);
        ExpectSeat(applied[0], 0, true, kTestAccount, SeatedSeatEnd::Present);
        ExpectSeat(applied[0], 1, true, kOtherTestAccount, SeatedSeatEnd::Away);
        ExpectSeat(applied[0], 2, true, kThirdAccount, SeatedSeatEnd::Present);

        // A return after the end settles nothing and finds the numbers in the lobby
        hub.Run();
        const size_t requests = hub.submitted.size();
        const ConnectionId bobAgain = hub.harness.Connect();
        hub.harness.JoinByToken(bobAgain, code, bobToken);
        EXPECT_EQ(hub.submitted.size(), requests);
        EXPECT_EQ(hub.Numbers(bobAgain), Seats(1, 1, 1));
    }

    TEST(RoomMatchRecordTest, GuestsAndComputersAreInTheMatchAsWhatTheyAreAndHearNoRecord) {
        RecordHub hub;
        const ConnectionId guest = hub.Host();
        const ConnectionId ann = hub.Guest(guest, kTestAccount);
        hub.harness.Start(guest);
        ASSERT_TRUE(PlayToTheEnd(hub.harness, {guest, ann}));

        const Vector<SeatedMatch> applied = hub.Applied();
        ASSERT_EQ(applied.size(), 1u);
        ExpectSeat(applied[0], 0, true, "", SeatedSeatEnd::Present);
        ExpectSeat(applied[0], 1, true, kTestAccount, SeatedSeatEnd::Present);
        ExpectSeat(applied[0], 2, false, "", SeatedSeatEnd::Present);

        hub.Run();
        EXPECT_EQ(hub.harness.Client(guest).Count(RoomMessageTypes::kRecord), 0u);
        EXPECT_EQ(hub.harness.Client(ann).Count(RoomMessageTypes::kRecord), 1u);
        EXPECT_EQ(hub.Numbers(guest), Seats({}, 1));
    }

    TEST(RoomMatchRecordTest, NothingIsAskedWithoutAnAccountOrWithoutARecordRule) {
        RecordHub hub;
        for (const auto& [account, game] : {Pair<StringView, StringView>{"", "cards"}, Pair<StringView, StringView>{kTestAccount, "plain"}}) {
            const ConnectionId host = hub.Host(account, game);
            hub.harness.Start(host);
            ASSERT_TRUE(PlayToTheEnd(hub.harness, {host})) << game.data();
            hub.harness.Leave(host);
        }
        EXPECT_EQ(hub.harness.Hub().GetRoomCount(), 0u);
        EXPECT_TRUE(hub.submitted.empty());
    }

    TEST(RoomMatchRecordTest, OnlyARoomThatSettlesAMatchDrawsAnIdFromTheRandomFunction) {
        // The codes a second room gets after a first one started: equal where nothing was drawn for the records
        const auto secondCode = [](bool records, StringView account) {
            RecordHub hub(HubHarness::MakeSettings(), records);
            const ConnectionId first = hub.Host(account);
            hub.harness.Start(first);
            const ConnectionId second = hub.Host();
            return hub.harness.Client(second).roomCode;
        };
        EXPECT_EQ(secondCode(true, ""), secondCode(false, ""));
        EXPECT_EQ(secondCode(false, kTestAccount), secondCode(false, ""));
        EXPECT_NE(secondCode(true, kTestAccount), secondCode(false, kTestAccount));
    }

    TEST(RoomMatchRecordTest, ARefusedStartKeepsNoMatchAndTheNextStartDoes) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount, "refusing");
        hub.refuseStart = true;
        hub.harness.Start(ann);
        EXPECT_FALSE(hub.harness.Client(ann).LastErrorCode().empty());
        hub.refuseStart = false;
        hub.harness.Start(ann);
        hub.harness.Leave(ann);
        EXPECT_EQ(hub.Applied().size(), 1u);
    }

    TEST(RoomMatchRecordTest, ALobbyThatClosesSettlesNothing) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount);
        hub.harness.Leave(ann);
        EXPECT_EQ(hub.harness.Hub().GetRoomCount(), 0u);
        EXPECT_TRUE(hub.Applied().empty());
    }

    TEST(RoomMatchRecordTest, AGameThatEndsInsideItsStartIsSettledOnce) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount, "instant");
        hub.harness.Start(ann);
        hub.harness.Tick(std::chrono::seconds(1));
        hub.harness.Leave(ann);
        const Vector<SeatedMatch> applied = hub.Applied();
        ASSERT_EQ(applied.size(), 1u);
        EXPECT_TRUE(applied[0].finished);
    }

    TEST(RoomMatchRecordTest, AResultThatIsNoCompleteObjectIsLeftOut) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount, "broken");
        hub.harness.Start(ann);
        hub.harness.Leave(ann);
        const Vector<SeatedMatch> applied = hub.Applied();
        ASSERT_EQ(applied.size(), 1u);
        EXPECT_TRUE(applied[0].result.empty()) << applied[0].result.c_str();
    }

    TEST(RoomMatchRecordTest, ANewMemberWithAnAccountBringsTheNumberTheStoreKnows) {
        RecordHub hub;
        const ConnectionId first = hub.Host(kTestAccount);
        hub.harness.Start(first);
        hub.harness.Leave(first);
        hub.Run();

        const ConnectionId ann = hub.Host(kTestAccount);
        ASSERT_EQ(hub.pending.size(), 1u);
        EXPECT_EQ(hub.pending.front().op, RoomRecordOp::Read);
        EXPECT_EQ(hub.pending.front().connection, 0u);
        EXPECT_EQ(hub.Numbers(ann), Seats());
        hub.Run();
        EXPECT_EQ(hub.Numbers(ann), Seats(1));

        const ConnectionId bob = hub.Guest(ann, kOtherTestAccount);
        // An account with no record has no number
        hub.Run();
        EXPECT_EQ(hub.Numbers(bob), Seats(1));
        // A request of the hub's own is answered to nobody
        EXPECT_EQ(hub.harness.Client(ann).Count(RoomMessageTypes::kRecord), 0u);
    }

    TEST(RoomMatchRecordTest, AResultReachesEveryRoomOfItsGameThatHoldsTheAccount) {
        RecordHub hub;
        const ConnectionId here = hub.Host(kTestAccount);
        const ConnectionId there = hub.Host(kTestAccount);
        const ConnectionId otherGame = hub.Host(kTestAccount, "instant");
        hub.Run();
        hub.harness.Start(here);
        ASSERT_TRUE(PlayToTheEnd(hub.harness, {here}));
        hub.Run();

        for (const ConnectionId id : {here, there}) {
            EXPECT_EQ(hub.Numbers(id), Seats(1)) << id;
            EXPECT_EQ(hub.harness.Client(id).Count(RoomMessageTypes::kRecord), 1u) << id;
        }
        EXPECT_EQ(hub.Numbers(otherGame), Seats());
        EXPECT_EQ(hub.harness.Client(otherGame).Count(RoomMessageTypes::kRecord), 0u);
    }

    TEST(RoomMatchRecordTest, AFailedResultChangesNothing) {
        RecordHub hub;
        const ConnectionId ann = hub.Host(kTestAccount);
        hub.FailOne();
        hub.harness.Start(ann);
        ASSERT_TRUE(PlayToTheEnd(hub.harness, {ann}));
        const size_t texts = hub.harness.Client(ann).received.size();
        hub.FailOne();
        EXPECT_EQ(hub.harness.Client(ann).received.size(), texts);
    }

}  // namespace BECore::Tests
