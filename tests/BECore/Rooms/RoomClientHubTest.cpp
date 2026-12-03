#include <BECore/Rooms/HubTransport.h>
#include <BECore/Rooms/RoomClientPlayer.h>
#include <BECore/Rooms/RoomTestTickets.h>
#include <Common/Printers.h>
#include <Rooms/RoomErrors.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using std::chrono::milliseconds;
        using std::chrono::seconds;

        constexpr StringView kUrl = "ws://hub.test";
        constexpr milliseconds kStep{10};
        constexpr int kMaxSteps = 20000;
        constexpr int kCardsPlayedInAHand = DemoCardGame::kTotalPlays;
        constexpr int64_t kUnixNow = 1'800'000'000;
        constexpr int64_t kTicketSeconds = 60;

        /// A RoomClientPlayer over the hub; @p judged off leaves the wire judge out
        struct Player : RoomClientPlayer {
            Player(HubWorld& world, bool judged, RoomClientSettings settings = {}) {
                RoomTransportFactory factory = world.Factory(links);
                settings.transportFactory = judged ? MakeJudgedFactory(std::move(factory), judge) : std::move(factory);
                client = MakeUnique<RoomClient>(std::move(settings));
            }

            ~Player() {
                // The transports of the client use the links
                client.reset();
            }

            HubClientLinks links;
        };

        /// A hub in memory and the clients of a table. The test moves time with Step(): the hub ticks, every client polls and acts
        class RoomClientHubTest : public ::testing::Test {
        protected:
            Player& AddPlayer(bool judged = true, RoomClientSettings settings = {}) {
                _players.push_back(MakeUnique<Player>(World(), judged, std::move(settings)));
                return *_players.back();
            }

            void Step(milliseconds step = kStep) {
                World().Advance(step);
                for (const auto& player : _players) {
                    player->client->Poll(World().Now());
                    player->TakeEvents();
                    EXPECT_TRUE(player->ActIfItsTurn());
                }
            }

            template <typename Condition>
            bool StepUntil(Condition&& condition, int maxSteps = kMaxSteps) {
                for (int i = 0; i < maxSteps; ++i) {
                    if (condition()) {
                        return true;
                    }
                    Step();
                }
                return condition();
            }

            /// The host makes a room of @p game and everybody else joins it; the client of every player is in the room afterwards
            void MakeLobby(StringView game, size_t humans, StringView options = "{}") {
                Player& host = AddPlayer();
                ASSERT_TRUE(host.client->Host(kUrl, game, "P0", options).has_value());
                ASSERT_TRUE(StepUntil([&] { return host.client->IsInRoom(); }));
                for (size_t i = 1; i < humans; ++i) {
                    Player& guest = AddPlayer();
                    ASSERT_TRUE(guest.client->Join(kUrl, host.client->GetRoom(), Format("P{}", i).c_str()).has_value());
                    ASSERT_TRUE(StepUntil([&] { return guest.client->IsInRoom(); }));
                }
            }

            [[nodiscard]] bool EveryoneSeesTheEnd() const {
                return std::all_of(_players.begin(), _players.end(), [](const auto& player) { return player->client->IsFinished(); });
            }

            /// The hub takes tickets and judges them at kUnixNow, which stands still. Before the first player
            void EnableAccounts() {
                World().Hub().EnableAccounts(RoomTicketVerifier(String(kTestTicketSecret), [] { return kUnixNow; }));
            }

            /// A player that hosts a room of `cards` with a fresh ticket of @p account and is in it
            void HostSigned(Player& host, StringView account = kTestAccount) {
                ASSERT_TRUE(host.client->Host(kUrl, "cards", "P0", "{}", false, std::nullopt, MakeTestTicket(account, kUnixNow + kTicketSeconds)).has_value());
                ASSERT_TRUE(StepUntil([&] { return host.client->IsInRoom(); }));
            }

            /// The hub of the table; a test that wants other times replaces it before anybody has joined
            HubWorld& World() {
                return *_world;
            }

            void ResetWorld(RoomHubSettings settings, bool useBroadcast = false) {
                ASSERT_TRUE(_players.empty());
                _world = MakeUnique<HubWorld>(std::move(settings), MakeSequence(11), useBroadcast);
            }

            UniquePtr<HubWorld> _world = MakeUnique<HubWorld>(HubWorld::MakeSettings(milliseconds(200)));
            Vector<UniquePtr<Player>> _players;
        };

        using Kind = RoomClientEventKind;

    }  // namespace

    TEST_F(RoomClientHubTest, TwoHumansAndTwoComputersPlayAHandAndNobodyPeeks) {
        ASSERT_NO_FATAL_FAILURE(MakeLobby("cards", 2));
        ASSERT_TRUE(_players[0]->client->Start().has_value());
        ASSERT_TRUE(StepUntil([&] { return EveryoneSeesTheEnd(); }));
        for (const auto& player : _players) {
            EXPECT_EQ(player->TableSize(), kCardsPlayedInAHand);
            EXPECT_GT(player->judge->texts, 3u);
            EXPECT_TRUE(player->judge->leaks.empty());
            EXPECT_EQ(player->Count(Kind::Error), 0u);
            EXPECT_EQ(player->Count(Kind::ConnectionLost), 0u);
        }
        EXPECT_EQ(_players[0]->client->GetSeat(), 0);
        EXPECT_EQ(_players[1]->client->GetSeat(), 1);
    }

    TEST_F(RoomClientHubTest, ASilentClientSeesItsTurnPlayedAtItsDeadline) {
        constexpr seconds kTurn{5};
        RoomHubSettings settings = HubWorld::MakeSettings();
        settings.timings.turnLimit = kTurn;
        ASSERT_NO_FATAL_FAILURE(ResetWorld(settings));
        ASSERT_NO_FATAL_FAILURE(MakeLobby("cards", 2, R"({"firstSeat":0})"));
        // The clients take what came and send nothing
        const auto wait = [this](milliseconds step) {
            World().Advance(step);
            for (const auto& player : _players) {
                player->client->Poll(World().Now());
                player->TakeEvents();
            }
        };
        ASSERT_TRUE(_players[0]->client->Start().has_value());
        wait(milliseconds(0));
        RoomClient& silent = *_players[0]->client;
        EXPECT_TRUE(silent.GetTurnDeadline() == Optional<RoomTime>(World().Now() + kTurn));
        EXPECT_FALSE(_players[1]->client->GetTurnDeadline().has_value());

        wait(kTurn - milliseconds(1));
        EXPECT_EQ(_players[0]->PlaysOf(0), 0);
        wait(milliseconds(1));
        EXPECT_EQ(_players[0]->PlaysOf(0), 1);
        EXPECT_FALSE(silent.GetTurnDeadline().has_value());
        EXPECT_TRUE(_players[1]->client->GetTurnDeadline().has_value());
        EXPECT_TRUE(silent.IsInRoom());
        EXPECT_EQ(_players[0]->Count(Kind::Error), 0u);
    }

    TEST_F(RoomClientHubTest, AGuestReadsTheTurnLimitTheHostAskedForFromTheListAndTheLobby) {
        constexpr seconds kAsked{20};
        Player& host = AddPlayer();
        ASSERT_TRUE(host.client->Host(kUrl, "cards", "P0", "{}", true, kAsked).has_value());
        ASSERT_TRUE(StepUntil([&] { return host.client->IsInRoom(); }));

        Player& guest = AddPlayer();
        ASSERT_TRUE(guest.client->ListRooms(kUrl, "cards").has_value());
        ASSERT_TRUE(StepUntil([&] { return guest.Count(Kind::RoomList) == 1u; }));
        ASSERT_EQ(guest.client->GetRoomList().rooms.size(), 1u);
        EXPECT_EQ(guest.client->GetRoomList().rooms[0].turnLimit, kAsked);

        ASSERT_TRUE(guest.client->Join(kUrl, host.client->GetRoom(), "P1").has_value());
        ASSERT_TRUE(StepUntil([&] { return guest.Count(Kind::LobbyChanged) == 1u; }));
        EXPECT_EQ(guest.client->GetLobby().turnLimit, kAsked);
        EXPECT_EQ(host.client->GetLobby().turnLimit, kAsked);
    }

    TEST_F(RoomClientHubTest, ARefusedTurnLimitIsAnErrorAndTheSameConnectionHostsAgain) {
        Player& host = AddPlayer();
        ASSERT_TRUE(host.client->Host(kUrl, "cards", "P0", "{}", false, seconds(1)).has_value());
        ASSERT_TRUE(StepUntil([&] { return host.Count(Kind::Error) == 1u; }));
        const RoomClientEvent* refused = host.Find(Kind::Error);
        EXPECT_EQ(refused->code, RoomErrors::kTurnLimitRefused);
        EXPECT_EQ(refused->ref, RoomMessageTypes::kCreateRoom);
        EXPECT_EQ(host.client->GetState(), RoomClientState::Connected);

        ASSERT_TRUE(host.client->Host(kUrl, "cards", "P0", "{}", false, RoomLimits::kMinHostTurnLimit).has_value());
        ASSERT_TRUE(StepUntil([&] { return host.client->IsInRoom() && host.Count(Kind::LobbyChanged) == 1u; }));
        EXPECT_EQ(host.client->GetLobby().turnLimit, RoomLimits::kMinHostTurnLimit);
        EXPECT_EQ(host.links.links.size(), 1u);
    }

    TEST_F(RoomClientHubTest, FourHumansPlayAHand) {
        ASSERT_NO_FATAL_FAILURE(MakeLobby("cards", 4));
        ASSERT_TRUE(_players[0]->client->Start().has_value());
        ASSERT_TRUE(StepUntil([&] { return EveryoneSeesTheEnd(); }));
        for (const auto& player : _players) {
            EXPECT_EQ(player->TableSize(), kCardsPlayedInAHand);
            EXPECT_TRUE(player->judge->leaks.empty());
            EXPECT_EQ(player->Count(Kind::Error), 0u);
        }
    }

    TEST_F(RoomClientHubTest, FourHumansPlayAHandOverASinkThatBroadcasts) {
        ResetWorld(HubWorld::MakeSettings(milliseconds(200)), true);
        ASSERT_NO_FATAL_FAILURE(MakeLobby("cards", 4));
        ASSERT_TRUE(_players[0]->client->Start().has_value());
        ASSERT_TRUE(StepUntil([&] { return EveryoneSeesTheEnd(); }));
        for (const auto& player : _players) {
            EXPECT_EQ(player->TableSize(), kCardsPlayedInAHand);
            EXPECT_TRUE(player->judge->leaks.empty());
            EXPECT_EQ(player->Count(Kind::Error), 0u);
        }
    }

    TEST_F(RoomClientHubTest, TheJudgeCatchesAGameThatLeaks) {
        // The negative control: the same hand on a game that sends every hand. If the judge could not fail, the tests above would prove nothing
        ASSERT_NO_FATAL_FAILURE(MakeLobby("cards-leaky", 2));
        ASSERT_TRUE(_players[0]->client->Start().has_value());
        ASSERT_TRUE(StepUntil([&] { return EveryoneSeesTheEnd(); }));
        size_t leaks = 0;
        for (const auto& player : _players) {
            leaks += player->judge->leaks.size();
        }
        EXPECT_GT(leaks, 0u);
    }

    TEST_F(RoomClientHubTest, AClientDroppedMidHandReconnectsInsideTheGraceAndPlaysOn) {
        ASSERT_NO_FATAL_FAILURE(MakeLobby("cards", 2));
        Player& dropped = *_players[1];
        const String token = dropped.client->GetSession().token;
        ASSERT_TRUE(_players[0]->client->Start().has_value());
        ASSERT_TRUE(StepUntil([&] { return dropped.client->HasView() && dropped.TableSize() >= 2; }));
        const int seat = dropped.client->GetSeat();

        World().Sever(dropped.links.Last());
        Step();
        EXPECT_EQ(dropped.client->GetState(), RoomClientState::Reconnecting);
        EXPECT_EQ(dropped.Count(Kind::ConnectionLost), 1u);

        ASSERT_TRUE(StepUntil([&] { return dropped.client->IsInRoom(); }, 200));
        EXPECT_EQ(dropped.Count(Kind::Resumed), 1u);
        EXPECT_EQ(dropped.client->GetSeat(), seat);
        EXPECT_EQ(dropped.client->GetSession().token, token);
        EXPECT_EQ(dropped.links.links.size(), 2u);

        ASSERT_TRUE(StepUntil([&] { return EveryoneSeesTheEnd(); }));
        for (const auto& player : _players) {
            EXPECT_EQ(player->TableSize(), kCardsPlayedInAHand);
            EXPECT_TRUE(player->judge->leaks.empty());
        }
    }

    TEST_F(RoomClientHubTest, APublicRoomIsListedAndJoinedFromTheListOnTheSameConnectionAndAHandIsPlayed) {
        Player& host = AddPlayer();
        ASSERT_TRUE(host.client->Host(kUrl, "cards", "P0", "{}", true).has_value());
        ASSERT_TRUE(StepUntil([&] { return host.client->IsInRoom(); }));

        Player& browser = AddPlayer();
        ASSERT_TRUE(browser.client->ListRooms(kUrl, "cards").has_value());
        ASSERT_TRUE(StepUntil([&] { return browser.Count(Kind::RoomList) == 1u; }));
        const RoomListMessage& listed = browser.client->GetRoomList();
        ASSERT_EQ(listed.rooms.size(), 1u);
        EXPECT_EQ(listed.rooms[0].room, host.client->GetRoom());
        EXPECT_EQ(listed.rooms[0].host, "P0");
        EXPECT_EQ(listed.rooms[0].taken, 1);
        EXPECT_EQ(listed.rooms[0].seats, DemoCardGame::kSeatCount);
        EXPECT_FALSE(listed.rooms[0].started);
        EXPECT_FALSE(listed.more);
        EXPECT_EQ(browser.client->GetState(), RoomClientState::Connected);

        ASSERT_TRUE(browser.client->Join(kUrl, listed.rooms[0].room, "P1").has_value());
        ASSERT_TRUE(StepUntil([&] { return browser.client->IsInRoom(); }));
        EXPECT_EQ(browser.links.links.size(), 1u);
        EXPECT_EQ(browser.client->GetRoom(), host.client->GetRoom());

        ASSERT_TRUE(host.client->Start().has_value());
        ASSERT_TRUE(StepUntil([&] { return EveryoneSeesTheEnd(); }));
        for (const auto& player : _players) {
            EXPECT_EQ(player->TableSize(), kCardsPlayedInAHand);
            EXPECT_TRUE(player->judge->leaks.empty());
            EXPECT_EQ(player->Count(Kind::Error), 0u);
        }
    }

    TEST_F(RoomClientHubTest, APrivateRoomIsNotSeenByABrowser) {
        Player& host = AddPlayer();
        ASSERT_TRUE(host.client->Host(kUrl, "cards", "P0").has_value());
        ASSERT_TRUE(StepUntil([&] { return host.client->IsInRoom(); }));

        Player& browser = AddPlayer();
        ASSERT_TRUE(browser.client->ListRooms(kUrl, "cards").has_value());
        ASSERT_TRUE(StepUntil([&] { return browser.Count(Kind::RoomList) == 1u; }));
        EXPECT_TRUE(browser.client->GetRoomList().rooms.empty());
        EXPECT_EQ(browser.Count(Kind::Error), 0u);
    }

    TEST_F(RoomClientHubTest, ABrowserThatAsksTooOftenGetsAnErrorAndKeepsItsConnection) {
        Player& browser = AddPlayer();
        ASSERT_TRUE(browser.client->ListRooms(kUrl, "cards").has_value());
        ASSERT_TRUE(StepUntil([&] { return browser.Count(Kind::RoomList) == 1u; }));
        // The burst is spent at once; the next list of the same moment is refused, the connection stays
        for (int i = 0; i < RoomLimits::kListBurst; ++i) {
            ASSERT_TRUE(browser.client->ListRooms(kUrl, "cards").has_value());
        }
        Step();
        ASSERT_GE(browser.Count(Kind::Error), 1u);
        const auto refused = std::find_if(browser.events.begin(), browser.events.end(), [](const RoomClientEvent& event) { return event.kind == Kind::Error; });
        EXPECT_EQ(refused->code, RoomErrors::kRateLimited);
        EXPECT_EQ(refused->ref, RoomMessageTypes::kListRooms);
        EXPECT_EQ(browser.client->GetState(), RoomClientState::Connected);
        EXPECT_EQ(browser.links.links.size(), 1u);
    }

    TEST_F(RoomClientHubTest, AClientThatReturnsAfterTheGraceFindsAComputerHasPlayedItsSeat) {
        ResetWorld(HubWorld::MakeSettings(seconds(1)));
        // Seat 0 moves first, so the hand stalls at seat 1 as soon as the client of seat 1 is gone
        ASSERT_NO_FATAL_FAILURE(MakeLobby("cards", 2, R"({"firstSeat":0})"));
        Player& away = *_players[1];
        Player& other = *_players[0];
        const String token = away.client->GetSession().token;
        ASSERT_TRUE(other.client->Start().has_value());
        // Seat 1 is cut off before the first move and kept away
        World().SetRefusing(true);
        World().Sever(away.links.Last());
        Step();
        ASSERT_EQ(away.client->GetState(), RoomClientState::Reconnecting);

        // Inside the grace nobody plays the seat; the turn comes to it and the hand stalls
        for (int i = 0; i < 2500; ++i) {
            Step();
        }
        EXPECT_EQ(other.PlaysOf(1), 0) << "nobody acts for a seat inside the grace";
        EXPECT_FALSE(other.client->IsFinished());

        // Past the grace a computer plays it; the hand moves on without the client
        ASSERT_TRUE(StepUntil([&] { return other.PlaysOf(1) > 0; }, 4000));
        const int playedWhileAway = other.PlaysOf(1);
        EXPECT_EQ(away.Count(Kind::Resumed), 0u);

        // The server is back: the client returns with the same token and takes its seat back
        World().SetRefusing(false);
        ASSERT_TRUE(StepUntil([&] { return away.client->IsInRoom(); }, 2000));
        EXPECT_EQ(away.Count(Kind::Resumed), 1u);
        EXPECT_EQ(away.client->GetSeat(), 1);
        EXPECT_EQ(away.client->GetSession().token, token);
        EXPECT_GE(away.PlaysOf(1), playedWhileAway);

        ASSERT_TRUE(StepUntil([&] { return EveryoneSeesTheEnd(); }));
        for (const auto& player : _players) {
            EXPECT_EQ(player->TableSize(), kCardsPlayedInAHand);
            EXPECT_TRUE(player->judge->leaks.empty());
        }
    }

    TEST_F(RoomClientHubTest, ASilentConnectionIsDroppedAndBroughtBack) {
        ASSERT_NO_FATAL_FAILURE(MakeLobby("cards", 2));
        Player& quiet = *_players[1];
        ASSERT_TRUE(_players[0]->client->Start().has_value());
        ASSERT_TRUE(StepUntil([&] { return quiet.client->HasView(); }));

        // The network eats everything in both directions and tells nobody
        quiet.links.Last().blackhole = true;
        ASSERT_TRUE(StepUntil([&] { return quiet.client->GetState() == RoomClientState::Reconnecting; }, 4000));
        EXPECT_EQ(quiet.Count(Kind::ConnectionLost), 1u);
        ASSERT_TRUE(StepUntil([&] { return quiet.client->IsInRoom(); }, 1000));
        EXPECT_EQ(quiet.Count(Kind::Resumed), 1u);
        ASSERT_TRUE(StepUntil([&] { return EveryoneSeesTheEnd(); }));
    }

    TEST_F(RoomClientHubTest, AnotherDeviceWithTheSessionTakesTheSeatAndTheFirstOneStaysOut) {
        ASSERT_NO_FATAL_FAILURE(MakeLobby("cards", 2));
        Player& first = *_players[1];
        ASSERT_TRUE(_players[0]->client->Start().has_value());
        ASSERT_TRUE(StepUntil([&] { return first.client->HasView(); }));
        const RoomSession session = first.client->GetSession();

        Player& second = AddPlayer();
        ASSERT_TRUE(second.client->Resume(session).has_value());
        ASSERT_TRUE(StepUntil([&] { return second.client->IsInRoom(); }, 200));
        EXPECT_EQ(second.Count(Kind::Resumed), 1u);
        EXPECT_EQ(second.client->GetSeat(), 1);

        // The first one is told it was replaced and does not reconnect to fight for the seat
        ASSERT_TRUE(StepUntil([&] { return first.client->GetState() == RoomClientState::Disconnected; }, 200));
        EXPECT_EQ(first.Count(Kind::Left), 1u);
        const auto closed = std::find_if(first.events.begin(), first.events.end(), [](const RoomClientEvent& event) { return event.kind == Kind::Closed; });
        ASSERT_NE(closed, first.events.end());
        EXPECT_EQ(closed->code, RoomClientCloseReasons::kReplaced);
        const size_t links = first.links.links.size();
        for (int i = 0; i < 1000; ++i) {
            Step();
        }
        EXPECT_EQ(first.links.links.size(), links);

        // The second plays the seat for the rest of the hand (the first has stopped acting)
        ASSERT_TRUE(StepUntil([&] { return _players[0]->client->IsFinished() && second.client->IsFinished(); }));
        EXPECT_EQ(second.TableSize(), kCardsPlayedInAHand);
        EXPECT_TRUE(second.judge->leaks.empty());
    }

    TEST_F(RoomClientHubTest, ASessionOfARoomThatNoLongerExistsEndsWithRoomGone) {
        ASSERT_NO_FATAL_FAILURE(MakeLobby("cards", 2));
        const RoomSession session = _players[1]->client->GetSession();
        // The only members leave the lobby: the room is closed
        ASSERT_TRUE(_players[1]->client->Leave().has_value());
        ASSERT_TRUE(_players[0]->client->Leave().has_value());
        Step();
        Step();
        ASSERT_EQ(World().Hub().GetRoomCount(), 0u);

        Player& late = AddPlayer(false);
        ASSERT_TRUE(late.client->Resume(session).has_value());
        ASSERT_TRUE(StepUntil([&] { return late.client->GetState() == RoomClientState::Disconnected; }, 200));
        ASSERT_FALSE(late.events.empty());
        EXPECT_EQ(late.events.back().kind, Kind::Closed);
        EXPECT_EQ(late.events.back().code, RoomClientCloseReasons::kRoomGone);
        EXPECT_FALSE(late.client->GetSession().IsValid());
    }

    TEST_F(RoomClientHubTest, SignedHostAndGuestHaveAccountsBesideAGuestUntilTheyLeave) {
        EnableAccounts();
        Player& host = AddPlayer();
        ASSERT_NO_FATAL_FAILURE(HostSigned(host));
        Player& signedGuest = AddPlayer();
        ASSERT_TRUE(signedGuest.client->Join(kUrl, host.client->GetRoom(), "P1", MakeTestTicket(kOtherTestAccount, kUnixNow + kTicketSeconds)).has_value());
        ASSERT_TRUE(StepUntil([&] { return signedGuest.client->IsInRoom(); }));
        Player& guest = AddPlayer();
        ASSERT_TRUE(guest.client->Join(kUrl, host.client->GetRoom(), "P2").has_value());
        ASSERT_TRUE(StepUntil([&] { return guest.client->IsInRoom() && !guest.client->GetLobby().seats.empty(); }));

        EXPECT_TRUE(host.client->HasAccount());
        EXPECT_TRUE(signedGuest.client->HasAccount());
        EXPECT_FALSE(guest.client->HasAccount());
        const Vector<LobbySeat>& seats = guest.client->GetLobby().seats;
        ASSERT_GE(seats.size(), 3u);
        EXPECT_TRUE(seats[0].account);
        EXPECT_TRUE(seats[1].account);
        EXPECT_FALSE(seats[2].account);

        ASSERT_TRUE(host.client->Leave().has_value());
        ASSERT_TRUE(StepUntil([&] { return !host.client->IsInRoom(); }));
        EXPECT_FALSE(host.client->HasAccount());
    }

    TEST_F(RoomClientHubTest, ARefusedTicketIsAnErrorAndTheSameConnectionHostsWithoutOne) {
        EnableAccounts();
        Player& player = AddPlayer();
        ASSERT_TRUE(player.client->Host(kUrl, "cards", "P0", "{}", false, std::nullopt, MakeTestTicket(kTestAccount, kUnixNow)).has_value());
        ASSERT_TRUE(StepUntil([&] { return player.Count(Kind::Error) == 1u; }));
        EXPECT_EQ(player.Find(Kind::Error)->code, RoomErrors::kTicketExpired);
        EXPECT_EQ(player.Find(Kind::Error)->ref, RoomMessageTypes::kCreateRoom);
        EXPECT_EQ(player.client->GetState(), RoomClientState::Connected);

        ASSERT_TRUE(player.client->Host(kUrl, "cards", "P0").has_value());
        ASSERT_TRUE(StepUntil([&] { return player.client->IsInRoom(); }));
        EXPECT_FALSE(player.client->HasAccount());
        EXPECT_EQ(player.links.links.size(), 1u);
    }

    TEST_F(RoomClientHubTest, AReturnByTokenKeepsTheAccountAfterADropAndFromASavedSession) {
        EnableAccounts();
        Player& host = AddPlayer();
        ASSERT_NO_FATAL_FAILURE(HostSigned(host));
        // In a lobby a drop frees the seat: only a started game keeps it
        ASSERT_TRUE(host.client->Start().has_value());
        ASSERT_TRUE(StepUntil([&] { return host.client->HasView(); }));
        const RoomSession session = host.client->GetSession();

        World().Sever(host.links.Last());
        Step();
        ASSERT_EQ(host.client->GetState(), RoomClientState::Reconnecting);
        EXPECT_TRUE(host.client->HasAccount()) << "the room stays readable while it is brought back";
        ASSERT_TRUE(StepUntil([&] { return host.client->IsInRoom(); }));
        EXPECT_EQ(host.Count(Kind::Resumed), 1u);
        EXPECT_TRUE(host.client->HasAccount());

        host.client->Disconnect();
        EXPECT_FALSE(host.client->HasAccount());
        Player& later = AddPlayer();
        ASSERT_TRUE(later.client->Resume(session).has_value());
        ASSERT_TRUE(StepUntil([&] { return later.client->IsInRoom(); }));
        EXPECT_TRUE(later.client->HasAccount());
    }

    TEST_F(RoomClientHubTest, ATicketTooLongForTheProtocolIsRefusedBeforeAnyConnection) {
        Player& player = AddPlayer();
        const String oversize(RoomLimits::kMaxTicketBytes + 1, 'a');
        const auto hosted = player.client->Host(kUrl, "cards", "P0", "{}", false, std::nullopt, oversize);
        const auto joined = player.client->Join(kUrl, "ABCDEF", "P0", oversize);
        ASSERT_FALSE(hosted.has_value());
        ASSERT_FALSE(joined.has_value());
        EXPECT_EQ(hosted.error().code, ControlErrors::kInvalidParams);
        EXPECT_EQ(joined.error().code, ControlErrors::kInvalidParams);
        EXPECT_TRUE(player.links.links.empty());
    }

}  // namespace BECore::Tests
