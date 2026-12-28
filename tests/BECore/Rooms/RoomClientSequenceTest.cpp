// Several RoomClients against one RoomHub under random operations: requests whose answers wait, refusals, lost links, a server that is down.
// The single cases are in RoomClientTest.cpp; here the seat and the host of every client are held to what the server has told it after every
// message it takes, and to what the hub holds once it has taken them all.

#include <BECore/Rooms/HubTransport.h>
#include <BECore/Rooms/RoomMessageText.h>
#include <Common/Printers.h>
#include <Common/SeededSequence.h>
#include <RoomClient/RoomClient.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomProtocol.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using std::chrono::milliseconds;
        using std::chrono::seconds;

        constexpr uint64_t kSeeds[] = {1, 7, 42, 1234, 2718, 31415, 65537, 99991};
        constexpr size_t kStepsPerSeed = 600;
        constexpr size_t kClients = 4;
        constexpr size_t kEveryEvent = ~size_t{0};
        constexpr milliseconds kSettleStep{100};
        constexpr int kMaxSettleSteps = 100;
        constexpr StringView kUrl = "ws://hub.test";

        struct Tally {
            bool twoRequestsInFlight = false;
            bool refusedTheHostsSeatAfterItsLobby = false;
            bool resumed = false;
            bool refusalWhileJoining = false;
        };

        /// What the server has told one client, read from the messages as the client takes them
        struct Told {
            bool inRoom = false;
            /// The connection of the room broke and `joined` has not come again
            bool lost = false;
            String room;
            int seat = -1;
            int hostSeat = -1;
            bool host = false;
        };

        /// A `choose_seat` whose answer the client has not taken yet
        struct PendingAnswer {
            /// The events of the inbox before the answer
            size_t ahead = 0;
            int seat = 0;
            bool refused = false;
            /// A lobby taken meanwhile made the asked seat another player's and the host's
            bool becameTheHosts = false;
        };

        struct SequenceClient {
            /// Before the client takes @p event of its current connection
            void Take(const RoomTransportEvent& event) {
                if (event.kind == RoomTransportEventKind::Closed) {
                    joinPending = false;
                    pending.clear();
                    told.lost = told.inRoom;
                    return;
                }
                Optional<int> lobbyHost;
                if (event.kind == RoomTransportEventKind::Text) {
                    const auto parsed = ParseServerMessage(event.text);
                    ASSERT_TRUE(parsed.has_value());
                    if (const auto* joined = std::get_if<JoinedMessage>(&*parsed)) {
                        tally->resumed |= told.lost;
                        told = {true, false, joined->room, joined->seat, -1, joined->host};
                        joinPending = false;
                    } else if (const auto* lobby = std::get_if<LobbyMessage>(&*parsed)) {
                        // The names of the test are the clients' own, so the lobby says which seat is this one's
                        const auto mine = std::ranges::find_if(lobby->seats, [this](const LobbySeat& entry) { return entry.kind == SeatKind::Human && entry.name == name; });
                        ASSERT_NE(mine, lobby->seats.end()) << "a lobby without its receiver";
                        told.seat = mine->seat;
                        told.hostSeat = lobby->hostSeat;
                        told.host = told.hostSeat == told.seat;
                        lobbyHost = lobby->hostSeat;
                    } else if (const auto* view = std::get_if<ViewMessage>(&*parsed)) {
                        told.seat = view->seat;
                        told.host = told.hostSeat == told.seat;
                    } else if (std::get_if<LeftMessage>(&*parsed)) {
                        told = {};
                    } else if (const auto* error = std::get_if<ErrorMessage>(&*parsed)) {
                        if (error->ref.empty() || error->ref == RoomMessageTypes::kCreateRoom || error->ref == RoomMessageTypes::kJoinRoom) {
                            joinPending = false;
                        } else {
                            tally->refusalWhileJoining |= joinPending;
                        }
                    }
                }
                for (size_t i = 0; i < pending.size();) {
                    PendingAnswer& answer = pending[i];
                    if (answer.ahead == 0) {
                        tally->refusedTheHostsSeatAfterItsLobby |= answer.refused && answer.becameTheHosts;
                        pending.erase(pending.begin() + static_cast<ptrdiff_t>(i));
                        continue;
                    }
                    --answer.ahead;
                    answer.becameTheHosts |= lobbyHost == answer.seat && told.seat != answer.seat;
                    ++i;
                }
            }

            /// The events that wait on the current connection
            [[nodiscard]] size_t CountWaiting() const {
                return links.links.empty() ? 0 : links.links.back()->toClient.size();
            }

            void Forget() {
                told = {};
                joinPending = false;
                pending.clear();
            }

            String name;
            Tally* tally = nullptr;
            HubClientLinks links;
            /// How many events the client may take now
            size_t budget = 0;
            Told told;
            /// A Host() or Join() was accepted and neither `joined` nor its refusal has been taken
            bool joinPending = false;
            Vector<PendingAnswer> pending;
            /// Last, so it goes first: its transports use the members above
            UniquePtr<RoomClient> client;
        };

        /// The hub's transport, which gives its client only as many events as the test has granted, so the client is looked at between any two
        class GatedTransport final : public IRoomTransport {
        public:
            GatedTransport(UniquePtr<IRoomTransport> inner, SequenceClient& owner) : _inner(std::move(inner)), _owner(owner) {}

            std::expected<void, String> Open(StringView url) override {
                return _inner->Open(url);
            }

            bool SendText(StringView text) override {
                return _inner->SendText(text);
            }

            void Close(uint16_t code, StringView reason) override {
                _retired = true;
                _inner->Close(code, reason);
            }

            void Abort() override {
                _retired = true;
                _inner->Abort();
            }

            bool PollEvent(RoomTransportEvent& event) override {
                // What a retired connection still holds is dropped by the client and tells it nothing
                if (_retired) {
                    return _inner->PollEvent(event);
                }
                if (_owner.budget == 0 || !_inner->PollEvent(event)) {
                    return false;
                }
                --_owner.budget;
                _owner.Take(event);
                return true;
            }

        private:
            UniquePtr<IRoomTransport> _inner;
            SequenceClient& _owner;
            bool _retired = false;
        };

        /// Short times, so that a sequence reaches the ends of rooms, and no limit a flood of requests would trip
        RoomHubSettings MakeHubSettings() {
            constexpr int kNoLimit = 1'000'000;
            RoomHubSettings settings = HubWorld::MakeSettings(milliseconds(100));
            settings.rateBurst = kNoLimit;
            settings.ratePerSecond = kNoLimit;
            settings.serverJoinBurst = kNoLimit;
            settings.maxFailedJoinsInRow = kNoLimit;
            settings.idleTimeout = seconds(4);
            settings.lobbyTimeout = seconds(6);
            settings.timings.reconnectGrace = milliseconds(500);
            settings.timings.abandonedTimeout = seconds(2);
            return settings;
        }

        /// No heartbeat: a client the test does not poll for a while must not call its link silent
        RoomClientSettings MakeClientSettings() {
            RoomClientSettings settings;
            settings.pingInterval = milliseconds(0);
            settings.silenceLimit = milliseconds(0);
            settings.connectTimeout = seconds(2);
            settings.backoffStart = milliseconds(100);
            settings.backoffMax = milliseconds(400);
            settings.reconnectGiveUp = seconds(3);
            return settings;
        }

        class SequenceRun {
        public:
            SequenceRun(uint64_t seed, Tally& tally)
                : _seed(seed), _random(seed), _world(MakeHubSettings(), MakeSequence(seed), false, {}, [this](ConnectionId, const String& text) { SeeSentText(text); }) {
                for (size_t i = 0; i < kClients; ++i) {
                    _clients.push_back(MakeUnique<SequenceClient>());
                    SequenceClient& added = *_clients.back();
                    added.name = Format("P{}", i);
                    added.tally = &tally;
                    RoomClientSettings settings = MakeClientSettings();
                    settings.transportFactory = [inner = _world.Factory(added.links), &added]() mutable -> UniquePtr<IRoomTransport> { return MakeUnique<GatedTransport>(inner(), added); };
                    added.client = MakeUnique<RoomClient>(std::move(settings));
                }
            }

            void Steps() {
                for (size_t step = 0; step < kStepsPerSeed && !::testing::Test::HasFailure(); ++step) {
                    Step();
                    Check();
                }
                if (!::testing::Test::HasFailure()) {
                    Settle();
                }
            }

        private:
            /// Every text the hub sends: the latest `lobby` of a room is what the hub holds about its seats and its host
            void SeeSentText(const String& text) {
                const auto parsed = ParseServerMessage(text);
                if (!parsed) {
                    return;
                }
                if (const auto* lobby = std::get_if<LobbyMessage>(&*parsed)) {
                    if (_hubLobbies.find(lobby->room) == _hubLobbies.end()) {
                        _rooms.push_back(lobby->room);
                    }
                    _hubLobbies[lobby->room] = LobbyText(*lobby);
                }
            }

            void Note(StringView text) {
                _trace.append(text.data(), text.size());
                _trace += "; ";
            }

            /// Mostly a client that @p wanted accepts, so an operation has something to do; sometimes any
            template <typename TWanted>
            SequenceClient& PickClient(TWanted&& wanted) {
                Vector<SequenceClient*> fitting;
                for (const auto& candidate : _clients) {
                    if (wanted(*candidate)) {
                        fitting.push_back(candidate.get());
                    }
                }
                if (fitting.empty() || _random.Chance(1, 8)) {
                    return *_random.Pick(_clients);
                }
                return *_random.Pick(fitting);
            }

            SequenceClient& PickSeated() {
                return PickClient([](const SequenceClient& candidate) { return candidate.client->IsInRoom(); });
            }

            void Step() {
                const size_t choice = _random.Below(100);
                if (choice < 16) {
                    HostOrJoin();
                } else if (choice < 36) {
                    ChooseSeat();
                } else if (choice < 42) {
                    SequenceClient& chosen = PickClient([](const SequenceClient& candidate) { return candidate.client->IsHost(); });
                    Note(Format("{} start", chosen.name));
                    (void)chosen.client->Start();
                } else if (choice < 48) {
                    Leave();
                } else if (choice < 51) {
                    SequenceClient& chosen = *_random.Pick(_clients);
                    Note(Format("{} disconnect", chosen.name));
                    chosen.client->Disconnect();
                    chosen.Forget();
                } else if (choice < 57) {
                    SequenceClient& chosen = PickSeated();
                    Note(Format("sever {}", chosen.name));
                    if (!chosen.links.links.empty()) {
                        _world.Sever(chosen.links.Last());
                    }
                } else if (choice < 59) {
                    const bool refusing = _random.Chance(1, 3);
                    Note(Format("refusing {}", refusing));
                    _world.SetRefusing(refusing);
                } else if (choice < 67) {
                    constexpr milliseconds kSteps[] = {milliseconds(50), milliseconds(50), milliseconds(200), milliseconds(200), milliseconds(600), milliseconds(2500), milliseconds(5000)};
                    const milliseconds step = _random.Pick(kSteps);
                    Note(Format("advance {}", step.count()));
                    _world.Advance(step);
                } else if (choice < 99) {
                    constexpr size_t kBudgets[] = {0, 1, 1, 1, 2, kEveryEvent};
                    SequenceClient& chosen = PickClient([](const SequenceClient& candidate) { return candidate.CountWaiting() > 0 || candidate.client->GetState() == RoomClientState::Reconnecting; });
                    const size_t budget = _random.Pick(kBudgets);
                    Note(Format("{} poll {}", chosen.name, budget == kEveryEvent ? -1 : static_cast<int>(budget)));
                    Poll(chosen, budget);
                } else {
                    Settle();
                }
            }

            void HostOrJoin() {
                SequenceClient& chosen = PickClient([](const SequenceClient& candidate) {
                    const RoomClientState state = candidate.client->GetState();
                    return state == RoomClientState::Disconnected || state == RoomClientState::Connected;
                });
                std::expected<void, ControlError> asked;
                if (!_rooms.empty() && _random.Chance(5, 6)) {
                    // Mostly the newest room, which is likely alive; an old one is a refusal
                    const String code = _random.Chance(3, 4) ? _rooms.back() : _random.Pick(_rooms);
                    Note(Format("{} join {}", chosen.name, code));
                    asked = chosen.client->Join(kUrl, code, chosen.name);
                } else {
                    Note(Format("{} host", chosen.name));
                    asked = chosen.client->Host(kUrl, "cards", chosen.name);
                }
                if (asked.has_value()) {
                    chosen.joinPending = true;
                }
            }

            void ChooseSeat() {
                SequenceClient& chosen = PickSeated();
                // One past the seats of the game, for that refusal
                const int seat = static_cast<int>(_random.Below(DemoCardGame::kSeatCount + 1));
                Note(Format("{} seat {}", chosen.name, seat));
                const size_t before = chosen.CountWaiting();
                if (!chosen.client->ChooseSeat(seat).has_value() || chosen.CountWaiting() == before) {
                    return;  // not sent, or the seat the player has, which the server answers with nothing
                }
                const auto answer = ParseServerMessage(chosen.links.Last().toClient[before].text);
                ASSERT_TRUE(answer.has_value());
                chosen.pending.push_back({before, seat, std::get_if<ErrorMessage>(&*answer) != nullptr});
                chosen.tally->twoRequestsInFlight |= chosen.pending.size() >= 2;
            }

            void Leave() {
                SequenceClient& chosen = PickSeated();
                Note(Format("{} leave", chosen.name));
                const bool reconnecting = chosen.client->GetState() == RoomClientState::Reconnecting;
                if (chosen.client->Leave().has_value() && reconnecting) {
                    chosen.Forget();
                }
            }

            /// One event to a Poll(), so the client is checked between any two. With @p events 0 only its timers run
            void Poll(SequenceClient& polled, size_t events) {
                bool took = true;
                for (size_t i = 0; i < std::max<size_t>(events, 1) && took && !::testing::Test::HasFailure(); ++i) {
                    polled.budget = std::min<size_t>(events, 1);
                    polled.client->Poll(_world.Now());
                    took = events > 0 && polled.budget == 0;
                    polled.budget = 0;
                    Check();
                }
            }

            /// Everything is delivered: the server is up, every attempt has ended one way or the other and no inbox holds anything
            void Settle() {
                Note("settle");
                _world.SetRefusing(false);
                bool quiet = false;
                for (int step = 0; step < kMaxSettleSteps && !quiet && !::testing::Test::HasFailure(); ++step) {
                    _world.Advance(kSettleStep);
                    for (const auto& polled : _clients) {
                        Poll(*polled, kEveryEvent);
                    }
                    quiet = std::ranges::all_of(_clients, [](const auto& candidate) {
                        const RoomClientState state = candidate->client->GetState();
                        return candidate->CountWaiting() == 0 && state != RoomClientState::Connecting && state != RoomClientState::Reconnecting;
                    });
                }
                EXPECT_TRUE(quiet || ::testing::Test::HasFailure()) << "never quiet, steps: " << _trace.c_str();
            }

            void Check() {
                SCOPED_TRACE(Format("seed {}, steps: {}", _seed, _trace).c_str());
                Vector<String> hostedRooms;
                for (const auto& entry : _clients) {
                    SequenceClient& checked = *entry;
                    const RoomClient& client = *checked.client;
                    const Told& told = checked.told;
                    const RoomClientState state = client.GetState();
                    SCOPED_TRACE(Format("client {}, state {}", checked.name, EnumUtils<RoomClientState>::ToString(state)).c_str());

                    if (told.inRoom && !told.lost) {
                        EXPECT_EQ(state, RoomClientState::InRoom);
                    } else if (!told.inRoom) {
                        EXPECT_NE(state, RoomClientState::InRoom);
                        EXPECT_NE(state, RoomClientState::Reconnecting);
                    }

                    // While it reconnects the room stays readable as it was
                    if (state == RoomClientState::InRoom || state == RoomClientState::Reconnecting) {
                        EXPECT_EQ(client.IsHost(), told.host) << "seat " << client.GetSeat() << ", told seat " << told.seat << ", host seat " << told.hostSeat;
                        EXPECT_EQ(client.GetRoom(), told.room);
                    } else {
                        EXPECT_FALSE(client.IsHost());
                        EXPECT_EQ(client.GetSeat(), -1);
                        EXPECT_TRUE(client.GetRoom().empty());
                    }

                    if (checked.joinPending && state == RoomClientState::Connected) {
                        // Refused, so it changes nothing; no request may be made while a join is unanswered
                        EXPECT_FALSE(checked.client->ListRooms(kUrl, "cards").has_value()) << "a request accepted while a join is unanswered";
                    }

                    if (state == RoomClientState::InRoom && checked.CountWaiting() == 0) {
                        // Every request is answered and every change delivered, so this is the hub's state
                        EXPECT_EQ(client.GetSeat(), told.seat);
                        EXPECT_EQ(LobbyText(client.GetLobby()), _hubLobbies[client.GetRoom()]);
                        if (client.IsHost()) {
                            EXPECT_EQ(std::ranges::find(hostedRooms, client.GetRoom()), hostedRooms.end()) << "two hosts of " << client.GetRoom().c_str();
                            hostedRooms.push_back(client.GetRoom());
                        }
                    }

                    if (state == RoomClientState::Disconnected) {
                        checked.Forget();
                    }
                }
            }

            uint64_t _seed = 0;
            SeededSequence _random;
            String _trace;
            HashMap<String, String> _hubLobbies;
            /// The codes of _hubLobbies, oldest first
            Vector<String> _rooms;
            // Before the clients: their transports use the world
            HubWorld _world;
            Vector<UniquePtr<SequenceClient>> _clients;
        };

    }  // namespace

    TEST(RoomClientSequenceTest, TheSeatAndTheHostStayTheServersUnderRandomOperations) {
        Tally tally;
        for (const uint64_t seed : kSeeds) {
            SCOPED_TRACE(Format("seed {}", seed).c_str());
            SequenceRun(seed, tally).Steps();
        }

        EXPECT_TRUE(tally.twoRequestsInFlight);
        EXPECT_TRUE(tally.refusedTheHostsSeatAfterItsLobby);
        EXPECT_TRUE(tally.resumed);
        EXPECT_TRUE(tally.refusalWhileJoining);
    }

}  // namespace BECore::Tests
