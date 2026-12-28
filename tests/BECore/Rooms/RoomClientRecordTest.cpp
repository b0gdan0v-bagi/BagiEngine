#include <BECore/RoomStore/ScriptedRoomStore.h>
#include <BECore/Rooms/FakeRoomTransport.h>
#include <BECore/Rooms/HubTransport.h>
#include <BECore/Rooms/RoomClientPlayer.h>
#include <BECore/Rooms/RoomMessageText.h>
#include <BECore/Rooms/RoomTestTickets.h>
#include <Common/Printers.h>
#include <RoomClient/RoomClient.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomLimits.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using std::chrono::milliseconds;
        using Kind = RoomClientEventKind;

        constexpr StringView kUrl = "ws://hub.test";
        constexpr StringView kOtherUrl = "ws://other.test";
        constexpr milliseconds kStep{10};
        constexpr int kMaxSteps = 20000;
        /// Long past every backoff of a client
        constexpr int kSettleSteps = 500;
        constexpr int64_t kUnixNow = 1'800'000'000;
        constexpr int64_t kTicketSeconds = 60;

        [[nodiscard]] String Ticket(StringView account = kTestAccount) {
            return MakeTestTicket(account, kUnixNow + kTicketSeconds);
        }

        template <typename TResult>
        [[nodiscard]] String CodeOf(const TResult& result) {
            return result.has_value() ? String() : result.error().code;
        }

        struct RecordPlayer : RoomClientPlayer {
            explicit RecordPlayer(HubWorld& world) {
                RoomClientSettings settings;
                settings.transportFactory = world.Factory(links);
                client = MakeUnique<RoomClient>(std::move(settings));
            }

            ~RecordPlayer() {
                // The transports of the client use the links
                client.reset();
            }

            HubClientLinks links;
            /// Off: the hand waits for this player for good
            bool plays = true;
        };

        /// RoomClients on a hub in memory that takes tickets and, after KeepRecords(), keeps records in a store the test can take down
        class RoomClientRecordTest : public ::testing::Test {
        protected:
            void KeepRecords() {
                _world.Hub().EnableAccounts(RoomTicketVerifier(String(kTestTicketSecret), [] { return kUnixNow; }));
                _world.EnableRecords(_store);
            }

            RecordPlayer& AddPlayer() {
                _players.push_back(MakeUnique<RecordPlayer>(_world));
                return *_players.back();
            }

            /// A player that hosts a room of `cards` with an account and is in it
            RecordPlayer& AddSignedHost() {
                RecordPlayer& host = AddPlayer();
                EXPECT_TRUE(host.client->Host(kUrl, "cards", "Ann", "{}", false, std::nullopt, Ticket()).has_value());
                EXPECT_TRUE(StepUntil([&] { return host.client->IsInRoom(); }));
                return host;
            }

            void Step() {
                _world.Advance(kStep);
                for (const auto& player : _players) {
                    player->client->Poll(_world.Now());
                    player->TakeEvents();
                    EXPECT_TRUE(!player->plays || player->ActIfItsTurn());
                }
            }

            template <typename Condition>
            [[nodiscard]] bool StepUntil(Condition&& condition) {
                for (int i = 0; i < kMaxSteps && !condition(); ++i) {
                    Step();
                }
                return condition();
            }

            [[nodiscard]] bool StepUntilCount(const RecordPlayer& player, Kind kind, size_t count) {
                return StepUntil([&] { return player.Count(kind) >= count; });
            }

            void Settle() {
                for (int i = 0; i < kSettleSteps; ++i) {
                    Step();
                }
            }

            // The store and the world outlive the players
            ScriptedRoomStore _store;
            HubWorld _world{HubWorld::MakeSettings()};
            Vector<UniquePtr<RecordPlayer>> _players;
        };

    }  // namespace

    TEST_F(RoomClientRecordTest, WithoutARoomARecordAndADeletionGoOverOneConnection) {
        KeepRecords();
        RecordPlayer& player = AddPlayer();
        RoomClient& client = *player.client;
        ASSERT_TRUE(client.RequestRecord(kUrl, "cards", Ticket()).has_value());
        ASSERT_TRUE(StepUntilCount(player, Kind::RecordChanged, 1));
        EXPECT_EQ(client.GetState(), RoomClientState::Connected);
        EXPECT_EQ(client.GetRecord().game, "cards");
        EXPECT_FALSE(client.GetRecord().record.number.has_value());

        ASSERT_TRUE(client.DeleteAccount(kUrl, Ticket()).has_value());
        ASSERT_TRUE(StepUntilCount(player, Kind::AccountDeleted, 1));
        EXPECT_EQ(client.GetRecord().game, "");
        EXPECT_EQ(_store.Count("delete"), 1u);
        EXPECT_EQ(player.links.links.size(), 1u);
        EXPECT_EQ(player.Count(Kind::Error), 0u);
    }

    TEST_F(RoomClientRecordTest, AMatchPushesTheRecordAndARoomAnswersForTheAccountOfTheSeat) {
        KeepRecords();
        RecordPlayer& host = AddSignedHost();
        RoomClient& client = *host.client;
        EXPECT_EQ(host.Count(Kind::RecordChanged), 0u);
        ASSERT_TRUE(client.Start().has_value());
        ASSERT_TRUE(StepUntilCount(host, Kind::RecordChanged, 1));
        EXPECT_TRUE(client.IsFinished());
        EXPECT_EQ(client.GetRecord().record.number, Optional<int64_t>(1));
        const String pushed = client.GetRecord().record.data;
        EXPECT_FALSE(pushed.empty());

        ASSERT_TRUE(client.RequestRecord(kUrl, "cards").has_value());
        ASSERT_TRUE(StepUntilCount(host, Kind::RecordChanged, 2));
        EXPECT_EQ(client.GetRecord().record.data, pushed);

        EXPECT_EQ(CodeOf(client.DeleteAccount(kUrl, {})), ControlErrors::kInvalidParams);
        EXPECT_TRUE(client.HasAccount());
        ASSERT_TRUE(client.DeleteAccount(kUrl, Ticket()).has_value());
        ASSERT_TRUE(StepUntilCount(host, Kind::AccountDeleted, 1));
        EXPECT_FALSE(client.HasAccount());
        EXPECT_TRUE(client.IsInRoom());
        EXPECT_EQ(client.GetRecord().game, "");
        EXPECT_EQ(host.Count(Kind::Error), 0u);
    }

    TEST_F(RoomClientRecordTest, ADroppedConnectionTakesTheRecordAndNothingIsAskedAgain) {
        KeepRecords();
        RecordPlayer& host = AddSignedHost();
        // In a lobby a drop frees the seat, so the hand is started and left unfinished
        host.plays = false;
        ASSERT_TRUE(host.client->Start().has_value());
        ASSERT_TRUE(StepUntil([&] { return host.client->HasView(); }));
        ASSERT_TRUE(host.client->RequestRecord(kUrl, "cards").has_value());
        ASSERT_TRUE(StepUntilCount(host, Kind::RecordChanged, 1));
        const size_t reads = _store.Count("read");

        // The hub has the second request, and the connection ends before its answer
        ASSERT_TRUE(host.client->RequestRecord(kUrl, "cards").has_value());
        _world.Sever(host.links.Last());
        ASSERT_TRUE(StepUntilCount(host, Kind::Resumed, 1));
        Settle();
        EXPECT_EQ(_store.Count("read"), reads + 1);
        EXPECT_EQ(host.Count(Kind::RecordChanged), 1u);
        EXPECT_EQ(host.client->GetRecord().game, "");

        // Without a room there is nothing to come back to
        RecordPlayer& visitor = AddPlayer();
        ASSERT_TRUE(visitor.client->RequestRecord(kUrl, "cards", Ticket(kOtherTestAccount)).has_value());
        Step();
        _world.Sever(visitor.links.Last());
        Settle();
        EXPECT_EQ(visitor.client->GetState(), RoomClientState::Disconnected);
        EXPECT_EQ(visitor.Count(Kind::Closed), 1u);
        EXPECT_EQ(visitor.Count(Kind::RecordChanged), 0u);
        EXPECT_EQ(visitor.links.links.size(), 1u);
        EXPECT_EQ(_store.Count("read"), reads + 2);
    }

    TEST_F(RoomClientRecordTest, AStorageThatCannotBeReachedIsAnErrorAndTheSameConnectionServesAnotherTry) {
        KeepRecords();
        _store.SetDown(true);
        RecordPlayer& player = AddPlayer();
        RoomClient& client = *player.client;
        ASSERT_TRUE(client.RequestRecord(kUrl, "cards", Ticket()).has_value());
        ASSERT_TRUE(StepUntilCount(player, Kind::Error, 1));
        ASSERT_TRUE(client.DeleteAccount(kUrl, Ticket()).has_value());
        ASSERT_TRUE(StepUntilCount(player, Kind::Error, 2));
        Vector<String> refused;
        for (const RoomClientEvent& event : player.events) {
            if (event.kind == Kind::Error) {
                refused.push_back(Format("{} {}", event.ref, event.code));
            }
        }
        EXPECT_EQ(refused, (Vector<String>{"get_record storage_unavailable", "delete_account storage_unavailable"}));
        EXPECT_EQ(player.Count(Kind::AccountDeleted), 0u);
        EXPECT_EQ(client.GetState(), RoomClientState::Connected);

        _store.SetDown(false);
        ASSERT_TRUE(client.RequestRecord(kUrl, "cards", Ticket()).has_value());
        ASSERT_TRUE(StepUntilCount(player, Kind::RecordChanged, 1));
        EXPECT_EQ(player.links.links.size(), 1u);
    }

    TEST_F(RoomClientRecordTest, AServerWithoutRecordsRefusesBothRequests) {
        RecordPlayer& player = AddPlayer();
        ASSERT_TRUE(player.client->RequestRecord(kUrl, "cards", Ticket()).has_value());
        ASSERT_TRUE(StepUntilCount(player, Kind::Error, 1));
        ASSERT_TRUE(player.client->DeleteAccount(kUrl, Ticket()).has_value());
        ASSERT_TRUE(StepUntilCount(player, Kind::Error, 2));
        for (const RoomClientEvent& event : player.events) {
            if (event.kind == Kind::Error) {
                EXPECT_EQ(event.code, RoomErrors::kNoRecords) << event.ref.c_str();
            }
        }
        EXPECT_EQ(player.client->GetState(), RoomClientState::Connected);
    }

    TEST_F(RoomClientRecordTest, ARequestThatCannotBeSentIsAnErrorOfTheCommand) {
        KeepRecords();
        RecordPlayer& player = AddPlayer();
        RoomClient& client = *player.client;
        const String oversize(RoomLimits::kMaxTicketBytes + 1, 'a');
        EXPECT_EQ(CodeOf(client.RequestRecord(kUrl, "cards")), ControlErrors::kInvalidParams);
        EXPECT_EQ(CodeOf(client.RequestRecord(kUrl, "cards", oversize)), ControlErrors::kInvalidParams);
        EXPECT_EQ(CodeOf(client.DeleteAccount(kUrl, {})), ControlErrors::kInvalidParams);
        EXPECT_EQ(CodeOf(client.DeleteAccount(kUrl, oversize)), ControlErrors::kInvalidParams);
        EXPECT_TRUE(player.links.links.empty());

        player.plays = false;
        ASSERT_TRUE(client.Host(kUrl, "cards", "Ann").has_value());
        EXPECT_EQ(CodeOf(client.RequestRecord(kUrl, "cards", Ticket())), RoomClientErrors::kWrongState) << "while connecting";
        ASSERT_TRUE(StepUntil([&] { return client.IsInRoom(); }));
        ASSERT_TRUE(client.Start().has_value());
        ASSERT_TRUE(StepUntil([&] { return client.HasView(); }));
        // A ticket meant for one server does not go out over the connection to another
        EXPECT_EQ(CodeOf(client.RequestRecord(kOtherUrl, "cards", Ticket())), RoomClientErrors::kWrongState);
        EXPECT_EQ(CodeOf(client.DeleteAccount(kOtherUrl, Ticket())), RoomClientErrors::kWrongState);

        _world.Sever(player.links.Last());
        Step();
        ASSERT_EQ(client.GetState(), RoomClientState::Reconnecting);
        EXPECT_EQ(CodeOf(client.RequestRecord(kUrl, "cards")), RoomClientErrors::kWrongState);
        EXPECT_EQ(CodeOf(client.DeleteAccount(kUrl, Ticket())), RoomClientErrors::kWrongState);
    }

    TEST(RoomClientRecordWireTest, ARefusedRecordRequestLeavesTheJoinBehindItWaiting) {
        FakeTransports transports;
        RoomClientSettings settings;
        settings.transportFactory = transports.Factory();
        RoomClient client(std::move(settings));
        ASSERT_TRUE(client.RequestRecord(kUrl, "cards", "a-ticket").has_value());
        FakeLink& link = transports.Last();
        link.PushOpened();
        client.Poll(RoomTime{});
        ASSERT_TRUE(client.Join(kUrl, "ABCDE", "Bob").has_value());

        link.PushText(ErrorText(RoomErrors::kNoRecords, "no records", RoomMessageTypes::kGetRecord));
        link.PushText(ErrorText(RoomErrors::kNoRecords, "no records", RoomMessageTypes::kDeleteAccount));
        client.Poll(RoomTime{});
        EXPECT_EQ(CodeOf(client.ListRooms(kUrl, "cards")), RoomClientErrors::kWrongState) << "the join has no answer yet";

        link.PushText(ErrorText(RoomErrors::kUnknownRoom, "no such room", RoomMessageTypes::kJoinRoom));
        client.Poll(RoomTime{});
        EXPECT_TRUE(client.ListRooms(kUrl, "cards").has_value());
    }

}  // namespace BECore::Tests
