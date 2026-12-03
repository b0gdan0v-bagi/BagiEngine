#include <BECore/Rooms/FakeSeatedGame.h>
#include <BECore/Rooms/RoomTestTimings.h>
#include <BECore/Rooms/TestClient.h>
#include <BECore/Rooms/TestRandom.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SharedPtr.h>
#include <Rooms/Room.h>
#include <Rooms/RoomErrors.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using std::chrono::milliseconds;

        const RoomTime kStart{std::chrono::seconds(1000)};
        constexpr milliseconds kLimit{10000};
        constexpr milliseconds kMs{1};

        RoomTime SinceStart(milliseconds sinceStart) {
            return kStart + sinceStart;
        }

        RoomTimings LimitTimings(milliseconds limit = kLimit) {
            RoomTimings timings = NoComputerDelayTimings();
            timings.turnLimit = limit;
            return timings;
        }

        /// How many actions each seat of a ReadyGame owes
        using Needed = Array<int, 4>;

        /// A ready check for four seats: every seat that owes an action has to act at once, and the game is over when none owes one.
        /// The only legal action is the empty object
        class ReadyGame : public ISeatedGame {
        public:
            explicit ReadyGame(const Needed& needed) : _owed(needed) {}

            int GetSeatCount() const override {
                return static_cast<int>(_owed.size());
            }

            std::expected<void, ControlError> Start(uint64_t, JsonView) override {
                ++_version;
                return {};
            }

            std::expected<UniquePtr<SeatedView>, ControlError> GetSeatView(int) const override {
                return MakeUnique<SeatedView>();
            }

            std::expected<UniquePtr<SeatedActions>, ControlError> GetSeatActions(int seat) const override {
                ++actionQuestions;
                auto actions = MakeUnique<SeatedActionList<SeatedAction>>();
                if (Owes(seat)) {
                    actions->Add(SeatedAction{});
                }
                return UniquePtr<SeatedActions>(std::move(actions));
            }

            std::expected<UniquePtr<SeatedOutcome>, ControlError> PerformSeatAction(int seat, JsonView action) override {
                if (!Owes(seat)) {
                    return std::unexpected(ControlError{String(SeatedGameErrors::kNotYourTurn), "nothing is owed"});
                }
                if (action.Size() != 0) {
                    return std::unexpected(ControlError{String(GameControlErrors::kIllegalAction), "only the empty object"});
                }
                --_owed[static_cast<size_t>(seat)];
                ++_version;
                return MakeUnique<SeatedOutcome>();
            }

            bool ChooseComputerAction(int seat, JsonWriter& action) const override {
                if (!Owes(seat)) {
                    return false;
                }
                action.BeginObject();
                action.EndObject();
                return true;
            }

            bool IsFinished() const override {
                return std::all_of(_owed.begin(), _owed.end(), [](int owed) { return owed == 0; });
            }

            uint64_t GetStateVersion() const override {
                return _version;
            }

            [[nodiscard]] int GetOwed(int seat) const {
                return _owed[static_cast<size_t>(seat)];
            }

            mutable int actionQuestions = 0;

        private:
            [[nodiscard]] bool Owes(int seat) const {
                return seat >= 0 && seat < GetSeatCount() && _owed[static_cast<size_t>(seat)] > 0;
            }

            Needed _owed;
            uint64_t _version = 0;
        };

        /// A room started at kStart with its first members on the seats from 0, and the game it made
        template <typename TGame>
        struct StartedRoom {
            SharedPtr<TGame*> game;  // shared: the factory inside the room fills it, the test reads it
            Room room;
            Vector<RoomMemberJoined> members;

            [[nodiscard]] const TGame& Game() const {
                return **game;
            }

            [[nodiscard]] PlayerId Player(int seat) const {
                return At(members, static_cast<size_t>(seat)).player;
            }

            [[nodiscard]] Optional<milliseconds> Left(int seat, RoomTime now) const {
                return room.GetTurnTimeLeft(Player(seat), now);
            }

            [[nodiscard]] std::expected<UniquePtr<SeatedOutcome>, ControlError> Act(int seat, RoomTime now, const String& action) {
                return room.PerformAction(Player(seat), now, room.GetGameVersion(), JsonDoc(action));
            }
        };

        template <typename TGame, typename TMake>
        StartedRoom<TGame> MakeStartedRoom(int humans, const RoomTimings& timings, StringView options, TMake make) {
            auto game = MakeShared<TGame*>(nullptr);
            SeatedGameFactory factory = [game, make]() -> UniquePtr<ISeatedGame> {
                auto made = make();
                *game = made.get();
                return made;
            };
            StartedRoom<TGame> started{game, Room("ABCDE", SeatedGameInfo{"timed", 4}, MakeSequence(3), std::move(factory), timings), {}};
            for (int i = 0; i < humans; ++i) {
                started.members.push_back(Require(started.room.AddMember(Format("P{}", i), kStart)));
            }
            EXPECT_TRUE(started.room.Start(started.Player(0), kStart, JsonDoc(options)).has_value());
            return started;
        }

        /// The demo card game, one seat to act at a time, with @p firstSeat to begin
        StartedRoom<FakeSeatedGame> MakeCardRoom(int humans, const RoomTimings& timings, int firstSeat = 0) {
            const String options = Format(R"({{"firstSeat":{}}})", firstSeat);
            return MakeStartedRoom<FakeSeatedGame>(humans, timings, options, [] { return MakeUnique<FakeSeatedGame>(); });
        }

        StartedRoom<ReadyGame> MakeReadyRoom(int humans, const RoomTimings& timings, const Needed& needed) {
            return MakeStartedRoom<ReadyGame>(humans, timings, "{}", [needed] { return MakeUnique<ReadyGame>(needed); });
        }

        /// A hub whose server runs @p serverLimit and lets a host choose from @p minHost to @p maxHost
        RoomHubSettings HostChoiceSettings(milliseconds serverLimit, milliseconds minHost = RoomLimits::kMinHostTurnLimit, milliseconds maxHost = RoomLimits::kMaxTurnLimit) {
            RoomHubSettings settings = HubHarness::MakeSettings();
            settings.timings.turnLimit = serverLimit;
            settings.minHostTurnLimit = minHost;
            settings.maxHostTurnLimit = maxHost;
            return settings;
        }

        /// A new connection that asks for a room of the demo game whose seat 0 begins, with @p asked as its `turnLimitMs`
        ConnectionId AskForRoom(HubHarness& harness, Optional<milliseconds> asked, bool isPublic = false) {
            const ConnectionId host = harness.Connect();
            harness.Send(host, CreateRoomMessage{"fake", "Ann", R"({"firstSeat":0})", isPublic, asked});
            return host;
        }

        /// The `turnLimitMs` of the last `lobby` the connection got; nothing when it names none or there is no lobby
        Optional<int64_t> LobbyLimit(HubHarness& harness, ConnectionId id) {
            const ReceivedMessage& lobby = Require(harness.Client(id).Last(RoomMessageTypes::kLobby));
            return GetParamInt(lobby.Root(), "turnLimitMs");
        }

        Optional<int64_t> Millis(milliseconds value) {
            return Optional<int64_t>(value.count());
        }

        /// A room of two humans, started: the host has seat 0 and the first turn
        struct HostedRoom {
            ConnectionId host = 0;
            ConnectionId guest = 0;
            const FakeSeatedGame* game = nullptr;
        };

        HostedRoom StartHostedRoom(HubHarness& harness, Optional<milliseconds> asked) {
            HostedRoom room;
            room.host = AskForRoom(harness, asked);
            room.guest = harness.Connect();
            harness.JoinByName(room.guest, harness.Client(room.host).roomCode, "Bob");
            harness.Start(room.host);
            room.game = harness.GetGame(harness.Client(room.host).roomCode);
            return room;
        }

        /// Whether the hub refused the last `create_room` of the connection for its limit, and left it in no room
        bool IsLimitRefused(HubHarness& harness, ConnectionId id) {
            const TestClient& client = harness.Client(id);
            const ReceivedMessage* error = client.Last(RoomMessageTypes::kError);
            return client.roomCode.empty() && !client.closed && error && error->GetString("code") == RoomErrors::kTurnLimitRefused && error->GetString("ref") == RoomMessageTypes::kCreateRoom;
        }

    }  // namespace

    TEST(RoomTurnLimitTest, WithoutALimitASilentPlayerIsNeverMovedForAndTheClockAsksTheGameNothing) {
        auto test = MakeReadyRoom(4, NoComputerDelayTimings(), {2, 1, 1, 1});
        ASSERT_TRUE(test.Act(0, SinceStart(kMs), "{}").has_value());
        const uint64_t version = test.room.GetGameVersion();
        EXPECT_FALSE(test.room.StepComputers(SinceStart(std::chrono::hours(100))));
        EXPECT_EQ(test.room.GetGameVersion(), version);
        EXPECT_FALSE(test.Left(1, SinceStart(kMs)).has_value());
        EXPECT_EQ(test.Game().actionQuestions, 0);
    }

    TEST(RoomTurnLimitTest, ATickThatChangesNothingAsksTheGameNothing) {
        auto test = MakeReadyRoom(4, LimitTimings(), {1, 1, 1, 1});
        const int asked = test.Game().actionQuestions;
        for (int second = 1; second < 10; ++second) {
            EXPECT_FALSE(test.room.StepComputers(SinceStart(std::chrono::seconds(second))));
        }
        EXPECT_EQ(test.Game().actionQuestions, asked);
    }

    TEST(RoomTurnLimitTest, TheSilentSeatGetsOneMoveAtTheLimitAndStaysThePersons) {
        auto test = MakeCardRoom(2, LimitTimings());
        EXPECT_EQ(test.Left(0, kStart), Optional<milliseconds>(kLimit));
        EXPECT_FALSE(test.Left(1, kStart).has_value()) << "not this seat's turn";
        EXPECT_FALSE(test.room.GetTurnTimeLeft(99, kStart).has_value());

        EXPECT_FALSE(test.room.StepComputers(SinceStart(kLimit - kMs)));
        // A started millisecond counts as one
        EXPECT_EQ(test.Left(0, SinceStart(kLimit) - std::chrono::microseconds(500)), Optional<milliseconds>(kMs));
        const uint64_t revision = test.room.GetLobbyRevision();
        EXPECT_TRUE(test.room.StepComputers(SinceStart(kLimit)));
        EXPECT_EQ(test.Game().GetPlayCount(), 1);
        EXPECT_EQ(test.Game().GetTurn(), 1);

        EXPECT_FALSE(test.room.IsSeatComputerControlled(0, SinceStart(kLimit)));
        EXPECT_TRUE(test.room.HasMember(test.Player(0)));
        EXPECT_EQ(test.room.GetLobbyRevision(), revision);
        const LobbySnapshot lobby = test.room.GetLobbySnapshot();
        EXPECT_EQ(At(lobby.seats, 0).kind, SeatKind::Human);
        EXPECT_TRUE(At(lobby.seats, 0).connected);

        // One move only: the next seat is a person's with its whole time ahead
        EXPECT_FALSE(test.room.StepComputers(SinceStart(kLimit)));
        EXPECT_FALSE(test.Left(0, SinceStart(kLimit)).has_value());
        EXPECT_EQ(test.Left(1, SinceStart(kLimit)), Optional<milliseconds>(kLimit));

        // The silent player's next turn starts with the full time again
        const RoomTime back = SinceStart(kLimit + std::chrono::seconds(3));
        ASSERT_TRUE(test.Act(1, back, CardActionText("c1_0")).has_value());
        EXPECT_TRUE(test.room.StepComputers(back));
        EXPECT_TRUE(test.room.StepComputers(back));
        ASSERT_EQ(test.Game().GetTurn(), 0);
        EXPECT_EQ(test.Left(0, back), Optional<milliseconds>(kLimit));
    }

    TEST(RoomTurnLimitTest, AComputersMoveStartsTheTimeOfTheSeatItGivesTheTurn) {
        auto test = MakeCardRoom(2, LimitTimings(), 3);
        EXPECT_FALSE(test.Left(0, kStart).has_value());
        const RoomTime moved = SinceStart(std::chrono::seconds(4));
        ASSERT_TRUE(test.room.StepComputers(moved));
        EXPECT_EQ(test.Left(0, moved), Optional<milliseconds>(kLimit));
    }

    TEST(RoomTurnLimitTest, AnActionAfterTheTimeAndBeforeTheMoveIsAccepted) {
        auto test = MakeCardRoom(2, LimitTimings());
        const RoomTime late = SinceStart(kLimit + std::chrono::seconds(5));
        EXPECT_EQ(test.Left(0, late), Optional<milliseconds>(milliseconds(0)));
        EXPECT_TRUE(test.Act(0, late, CardActionText("c0_1")).has_value());
        EXPECT_FALSE(test.room.StepComputers(late));
        EXPECT_EQ(test.Game().GetPlayCount(), 1);
    }

    TEST(RoomTurnLimitTest, ASeatThatStillHasToActAfterItsOwnMoveGetsTheFullTimeAgain) {
        auto test = MakeReadyRoom(2, LimitTimings(), {2, 1, 0, 0});
        const RoomTime moved = SinceStart(std::chrono::seconds(4));
        ASSERT_TRUE(test.Act(0, moved, "{}").has_value());
        EXPECT_EQ(test.Left(0, moved), Optional<milliseconds>(kLimit));
        EXPECT_EQ(test.Left(1, moved), Optional<milliseconds>(kLimit - std::chrono::seconds(4)));

        // The same after a move the computer made for it
        auto silent = MakeReadyRoom(1, LimitTimings(), {2, 0, 0, 0});
        ASSERT_TRUE(silent.room.StepComputers(SinceStart(kLimit)));
        EXPECT_EQ(silent.Game().GetOwed(0), 1);
        EXPECT_FALSE(silent.room.StepComputers(SinceStart(kLimit + kLimit - kMs)));
        EXPECT_TRUE(silent.room.StepComputers(SinceStart(kLimit + kLimit)));
        EXPECT_EQ(silent.Game().GetOwed(0), 0);
    }

    TEST(RoomTurnLimitTest, AReadyCheckNobodyAnswersIsAnsweredSeatBySeat) {
        auto test = MakeReadyRoom(3, LimitTimings(), {1, 1, 1, 1});
        const milliseconds answeredAt = std::chrono::seconds(3);
        ASSERT_TRUE(test.Act(1, SinceStart(answeredAt), "{}").has_value());
        EXPECT_FALSE(test.Left(1, SinceStart(answeredAt)).has_value());
        EXPECT_EQ(test.Left(0, SinceStart(answeredAt)), Optional<milliseconds>(kLimit - answeredAt));
        EXPECT_EQ(test.Left(2, SinceStart(answeredAt)), Optional<milliseconds>(kLimit - answeredAt));

        // The empty seat is the computer's at once; its move leaves the people's time alone
        ASSERT_TRUE(test.room.StepComputers(SinceStart(answeredAt)));
        EXPECT_EQ(test.Game().GetOwed(3), 0);
        EXPECT_EQ(test.Left(0, SinceStart(answeredAt)), Optional<milliseconds>(kLimit - answeredAt));
        EXPECT_FALSE(test.room.StepComputers(SinceStart(kLimit - kMs)));

        // One move a call, in seat order
        EXPECT_TRUE(test.room.StepComputers(SinceStart(kLimit)));
        EXPECT_EQ(test.Game().GetOwed(0), 0);
        EXPECT_EQ(test.Game().GetOwed(2), 1);
        EXPECT_EQ(test.Left(2, SinceStart(kLimit)), Optional<milliseconds>(milliseconds(0)));
        EXPECT_TRUE(test.room.StepComputers(SinceStart(kLimit)));
        EXPECT_EQ(test.Game().GetOwed(2), 0);

        EXPECT_EQ(test.room.GetPhase(), RoomPhase::Finished);
        for (int seat = 0; seat < 3; ++seat) {
            EXPECT_FALSE(test.Left(seat, SinceStart(kLimit)).has_value()) << "seat " << seat;
        }
        EXPECT_FALSE(test.room.StepComputers(SinceStart(std::chrono::hours(1))));
    }

    TEST(RoomTurnLimitTest, NothingButTheSeatsOwnMoveMovesItsTime) {
        auto test = MakeCardRoom(2, LimitTimings());
        const PlayerId silent = test.Player(0);
        const RoomTime now = SinceStart(std::chrono::seconds(2));
        const uint64_t version = test.room.GetGameVersion();

        // Refused actions of the seat itself and of another one
        EXPECT_FALSE(test.room.PerformAction(silent, now, version + 1, CardActionDoc("c0_0")).has_value());
        EXPECT_FALSE(test.Act(0, now, CardActionText("c1_0")).has_value());
        EXPECT_FALSE(test.Act(0, now, "{}").has_value());
        EXPECT_FALSE(test.Act(1, now, CardActionText("c1_0")).has_value());

        // A drop, an action while away, a return, and a second connection with the token
        ASSERT_TRUE(test.room.MarkAway(silent, now));
        EXPECT_FALSE(test.Act(0, now, CardActionText("c0_0")).has_value());
        ASSERT_TRUE(test.room.MarkReturned(silent, test.members[0].token).has_value());
        ASSERT_TRUE(test.room.MarkReturned(silent, test.members[0].token).has_value());

        EXPECT_EQ(test.Left(0, now), Optional<milliseconds>(kLimit - std::chrono::seconds(2)));
        EXPECT_TRUE(test.room.StepComputers(SinceStart(kLimit)));
    }

    TEST(RoomTurnLimitTest, APlayerAwayInsideTheGraceIsMovedForAtTheLimit) {
        auto test = MakeCardRoom(2, LimitTimings());
        ASSERT_TRUE(test.room.MarkAway(test.Player(0), kStart));
        EXPECT_FALSE(test.room.StepComputers(SinceStart(kLimit - kMs)));
        EXPECT_TRUE(test.room.StepComputers(SinceStart(kLimit)));
        EXPECT_FALSE(test.room.IsSeatComputerControlled(0, SinceStart(kLimit))) << "still inside the grace";
        EXPECT_EQ(At(test.room.GetLobbySnapshot().seats, 0).kind, SeatKind::Human);
    }

    TEST(RoomTurnLimitTest, TheMoveForAPersonWaitsForTheComputerDelay) {
        RoomTimings timings = LimitTimings(milliseconds(100));
        timings.computerDelay = milliseconds(800);
        auto test = MakeReadyRoom(2, timings, {1, 1, 0, 0});
        EXPECT_FALSE(test.room.StepComputers(SinceStart(milliseconds(100)))) << "the delay counts from the start";
        EXPECT_TRUE(test.room.StepComputers(SinceStart(milliseconds(800))));
        EXPECT_FALSE(test.room.StepComputers(SinceStart(milliseconds(1599)))) << "and from the last move made for a person";
        EXPECT_TRUE(test.room.StepComputers(SinceStart(milliseconds(1600))));
    }

    TEST(RoomTurnLimitTest, ALimitOutOfRangeIsCutToIt) {
        auto negative = MakeCardRoom(1, LimitTimings(milliseconds(-5)));
        EXPECT_FALSE(negative.Left(0, kStart).has_value());
        EXPECT_FALSE(negative.room.StepComputers(SinceStart(std::chrono::hours(100))));

        auto endless = MakeCardRoom(1, LimitTimings(milliseconds::max()));
        EXPECT_EQ(endless.Left(0, kStart), Optional<milliseconds>(RoomLimits::kMaxTurnLimit));
        EXPECT_FALSE(endless.room.StepComputers(kStart));
    }

    TEST(RoomTurnLimitTest, TheLobbyAndTheListingNameTheLimitTheRoomRuns) {
        const auto expectLimit = [](const RoomTimings& timings, milliseconds expected) {
            const auto test = MakeCardRoom(1, timings);
            EXPECT_EQ(test.room.GetLobbySnapshot().turnLimit, expected);
            EXPECT_EQ(test.room.GetListing().turnLimit, expected);
        };
        expectLimit(LimitTimings(), kLimit);
        expectLimit(NoComputerDelayTimings(), milliseconds(0));
        // The cut value, not the one asked for
        expectLimit(LimitTimings(milliseconds(-5)), milliseconds(0));
        expectLimit(LimitTimings(milliseconds::max()), RoomLimits::kMaxTurnLimit);
    }

    TEST(RoomTurnLimitTest, ThroughTheHubTheTimeCountsFromTheActionAndOnlyThePlayersTurnIsPlayed) {
        RoomHubSettings settings = HubHarness::MakeSettings();
        settings.timings.turnLimit = kLimit;
        HubHarness harness(settings);
        const Vector<ConnectionId> players = harness.MakeLobby(2, "fake", R"({"firstSeat":0})");
        harness.Start(At(players, 0));
        const FakeSeatedGame& game = Require(harness.GetGame(harness.Client(At(players, 0)).roomCode));

        const milliseconds actedAt = std::chrono::seconds(6);
        harness.Tick(actedAt);
        ASSERT_TRUE(harness.PlayFirstAction(At(players, 0)));
        ASSERT_EQ(game.GetPlayCount(), 1);

        harness.Tick(kLimit - kMs);
        EXPECT_EQ(game.GetPlayCount(), 1);
        const size_t lobbies = harness.Client(At(players, 1)).Count(RoomMessageTypes::kLobby);
        harness.Tick(kMs);
        EXPECT_EQ(game.GetPlayCount(), 2);
        EXPECT_EQ(harness.Client(At(players, 1)).Count(RoomMessageTypes::kLobby), lobbies) << "nobody's place in the room changed";
        EXPECT_EQ(harness.Client(At(players, 1)).LastErrorCode(), "");
    }

    TEST(RoomTurnLimitTest, ThroughTheHubADropAReturnAndAReplacingConnectionLeaveTheTimeRunning) {
        RoomHubSettings settings = HubHarness::MakeSettings();
        settings.timings.turnLimit = kLimit;
        HubHarness harness(settings);
        const Vector<ConnectionId> players = harness.MakeLobby(2, "fake", R"({"firstSeat":0})");
        harness.Start(At(players, 0));
        const String code = harness.Client(At(players, 0)).roomCode;
        const String token = harness.Client(At(players, 0)).token;
        const FakeSeatedGame& game = Require(harness.GetGame(code));

        harness.Tick(std::chrono::seconds(2));
        harness.Disconnect(At(players, 0));
        harness.Tick(std::chrono::seconds(1));
        const ConnectionId returned = harness.Connect();
        harness.JoinByToken(returned, code, token);
        harness.Tick(std::chrono::seconds(1));
        const ConnectionId replacing = harness.Connect();
        harness.JoinByToken(replacing, code, token);
        harness.Ping(replacing);
        ASSERT_EQ(harness.Client(replacing).seat, 0);

        harness.Tick(kLimit - std::chrono::seconds(4) - kMs);
        EXPECT_EQ(game.GetPlayCount(), 0);
        harness.Tick(kMs);
        EXPECT_EQ(game.GetPlayCount(), 1);
    }

    TEST(RoomTurnLimitTest, EachSeatIsToldOnlyItsOwnTimeAndWhatIsLeftOfIt) {
        RoomHubSettings settings = HubHarness::MakeSettings();
        settings.timings.turnLimit = kLimit;
        HubHarness harness(settings, false, MakeSequence(42),
                           [](HubHarness&, SeatedGameRegistry& registry) { EXPECT_TRUE(registry.Register(SeatedGameInfo{"ready", 4}, [] { return MakeUnique<ReadyGame>(Needed{2, 1, 0, 0}); })); });
        const Vector<ConnectionId> players = harness.MakeLobby(3, "ready");
        harness.Start(At(players, 0));

        const auto timeOf = [&harness](ConnectionId id) -> Optional<int64_t> {
            const ReceivedMessage& view = Require(harness.Client(id).Last(RoomMessageTypes::kView));
            return GetParamInt(view.Root(), "timeLeftMs");
        };
        const auto left = [](milliseconds rest) { return Optional<int64_t>(rest.count()); };
        EXPECT_EQ(timeOf(At(players, 0)), left(kLimit));
        EXPECT_EQ(timeOf(At(players, 1)), left(kLimit));
        EXPECT_FALSE(timeOf(At(players, 2)).has_value());

        harness.Tick(std::chrono::seconds(3));
        ASSERT_TRUE(harness.PlayFirstAction(At(players, 0)));
        EXPECT_EQ(timeOf(At(players, 0)), left(kLimit));
        EXPECT_EQ(timeOf(At(players, 1)), left(kLimit - std::chrono::seconds(3)));

        // The view after a stale action and the view of a return carry the rest as of then
        harness.Tick(std::chrono::seconds(1));
        harness.SendText(At(players, 1), R"({"v":1,"type":"action","version":0,"action":{}})");
        EXPECT_EQ(harness.Client(At(players, 1)).LastErrorCode(), RoomErrors::kStaleAction);
        EXPECT_EQ(timeOf(At(players, 1)), left(kLimit - std::chrono::seconds(4)));

        const String code = harness.Client(At(players, 1)).roomCode;
        const String token = harness.Client(At(players, 1)).token;
        harness.Disconnect(At(players, 1));
        harness.Tick(std::chrono::seconds(1));
        const ConnectionId returned = harness.Connect();
        harness.JoinByToken(returned, code, token);
        EXPECT_EQ(timeOf(returned), left(kLimit - std::chrono::seconds(5)));

        for (const auto& [id, client] : harness.Clients()) {
            for (const ReceivedMessage& message : client.received) {
                if (message.type != RoomMessageTypes::kView || client.seat == 2) {
                    EXPECT_EQ(message.text.find("timeLeftMs"), String::npos) << message.text.c_str();
                }
            }
        }
    }

    TEST(RoomTurnLimitTest, TwoRoomsOfOneHubRunTheirOwnLimits) {
        constexpr milliseconds kServer = std::chrono::seconds(30);
        constexpr milliseconds kShort = std::chrono::seconds(15);
        constexpr milliseconds kLong = std::chrono::seconds(45);
        HubHarness harness(HostChoiceSettings(kServer));
        const HostedRoom quick = StartHostedRoom(harness, kShort);
        const HostedRoom slow = StartHostedRoom(harness, kLong);
        const HostedRoom plain = StartHostedRoom(harness, std::nullopt);
        ASSERT_TRUE(quick.game && slow.game && plain.game);
        const auto timeLeft = [&harness](ConnectionId id) { return GetParamInt(Require(harness.Client(id).Last(RoomMessageTypes::kView)).Root(), "timeLeftMs"); };
        EXPECT_EQ(timeLeft(quick.host), Millis(kShort));
        EXPECT_EQ(timeLeft(slow.host), Millis(kLong));
        EXPECT_EQ(timeLeft(plain.host), Millis(kServer));

        harness.Tick(kShort - kMs);
        EXPECT_EQ(quick.game->GetPlayCount(), 0);
        harness.Tick(kMs);
        EXPECT_EQ(quick.game->GetPlayCount(), 1);
        EXPECT_EQ(timeLeft(quick.guest), Millis(kShort));

        harness.Tick(kServer - kShort - kMs);
        EXPECT_EQ(plain.game->GetPlayCount(), 0);
        harness.Tick(kMs);
        EXPECT_EQ(plain.game->GetPlayCount(), 1);
        EXPECT_EQ(slow.game->GetPlayCount(), 0);

        harness.Tick(kLong - kServer - kMs);
        EXPECT_EQ(slow.game->GetPlayCount(), 0);
        harness.Tick(kMs);
        EXPECT_EQ(slow.game->GetPlayCount(), 1);
    }

    TEST(RoomTurnLimitTest, AHostThatAsksForNoLimitHasNoneAndOneThatNamesNothingHasTheServers) {
        HubHarness harness(HostChoiceSettings(kLimit));
        const HostedRoom plain = StartHostedRoom(harness, std::nullopt);
        const HostedRoom endless = StartHostedRoom(harness, milliseconds(0));
        ASSERT_TRUE(plain.game && endless.game);
        EXPECT_EQ(LobbyLimit(harness, plain.guest), Millis(kLimit));
        EXPECT_FALSE(LobbyLimit(harness, endless.guest).has_value());
        EXPECT_FALSE(Require(harness.Client(endless.host).Last(RoomMessageTypes::kView)).Find("timeLeftMs").has_value());

        harness.Tick(kLimit);
        EXPECT_EQ(plain.game->GetPlayCount(), 1);
        harness.Tick(std::chrono::hours(1));
        EXPECT_EQ(endless.game->GetPlayCount(), 0);
    }

    TEST(RoomTurnLimitTest, AHostsLimitIsTakenAtBothBoundsAndRefusedJustOutside) {
        constexpr milliseconds kLowest = std::chrono::seconds(2);
        constexpr milliseconds kHighest = std::chrono::seconds(60);
        HubHarness harness(HostChoiceSettings(milliseconds(0), kLowest, kHighest));
        for (const milliseconds asked : {kLowest, kHighest}) {
            const ConnectionId host = AskForRoom(harness, asked);
            ASSERT_FALSE(harness.Client(host).roomCode.empty()) << asked.count();
            EXPECT_EQ(LobbyLimit(harness, host), Millis(asked));
        }
        const size_t rooms = harness.Hub().GetRoomCount();
        for (const milliseconds asked : {kMs, kLowest - kMs, kHighest + kMs, milliseconds(RoomLimits::kMaxTurnLimit)}) {
            EXPECT_TRUE(IsLimitRefused(harness, AskForRoom(harness, asked))) << asked.count();
        }
        EXPECT_EQ(harness.Hub().GetRoomCount(), rooms);
    }

    TEST(RoomTurnLimitTest, NoLimitCountsAgainstACapOnlyWhereTheServerHasALimit) {
        constexpr milliseconds kCap = std::chrono::minutes(5);
        HubHarness limited(HostChoiceSettings(kLimit, kLimit, kCap));
        EXPECT_TRUE(IsLimitRefused(limited, AskForRoom(limited, milliseconds(0))));
        EXPECT_EQ(limited.Hub().GetRoomCount(), 0u);

        HubHarness unlimited(HostChoiceSettings(milliseconds(0), kLimit, kCap));
        const ConnectionId host = AskForRoom(unlimited, milliseconds(0));
        ASSERT_FALSE(unlimited.Client(host).roomCode.empty());
        EXPECT_FALSE(LobbyLimit(unlimited, host).has_value());
    }

    TEST(RoomTurnLimitTest, TheCapBoundsWhatAHostAsksAndNotTheServersOwnLimit) {
        constexpr milliseconds kServer = std::chrono::minutes(10);
        HubHarness harness(HostChoiceSettings(kServer, kLimit, std::chrono::minutes(1)));
        const ConnectionId host = AskForRoom(harness, std::nullopt);
        ASSERT_FALSE(harness.Client(host).roomCode.empty());
        EXPECT_EQ(LobbyLimit(harness, host), Millis(kServer));
    }

    TEST(RoomTurnLimitTest, WithAMaximumOfZeroNoHostMayChooseAndARoomStillTakesTheServersLimit) {
        for (const milliseconds server : {milliseconds(0), kLimit}) {
            HubHarness harness(HostChoiceSettings(server, kLimit, milliseconds(0)));
            for (const milliseconds asked : {milliseconds(0), kLimit}) {
                EXPECT_TRUE(IsLimitRefused(harness, AskForRoom(harness, asked))) << "server " << server.count() << ", asked " << asked.count();
            }
            const ConnectionId host = AskForRoom(harness, std::nullopt);
            ASSERT_FALSE(harness.Client(host).roomCode.empty());
            EXPECT_EQ(LobbyLimit(harness, host).value_or(0), server.count());
        }
    }

    TEST(RoomTurnLimitTest, ARefusedLimitLeavesNothingBehind) {
        HubHarness fresh(HostChoiceSettings(milliseconds(0)));
        const String firstCode = fresh.Client(AskForRoom(fresh, std::nullopt)).roomCode;

        HubHarness harness(HostChoiceSettings(milliseconds(0)));
        const ConnectionId host = AskForRoom(harness, kMs);
        // More refusals than failed joins close a connection
        for (int attempt = 0; attempt < RoomLimits::kMaxFailedJoinsInRow; ++attempt) {
            harness.Send(host, CreateRoomMessage{"fake", "Ann", String(), false, kMs});
        }
        EXPECT_TRUE(IsLimitRefused(harness, host));
        EXPECT_EQ(harness.Hub().GetRoomCount(), 0u);

        harness.Send(host, CreateRoomMessage{"fake", "Ann", String(), false, std::nullopt});
        EXPECT_EQ(harness.Hub().GetRoomCount(), 1u);
        EXPECT_EQ(harness.Client(host).roomCode, firstCode) << "a refusal draws no room code";
    }

    TEST(RoomTurnLimitTest, AGuestSeesTheHostsLimitInTheListAndInTheLobby) {
        constexpr milliseconds kAsked = std::chrono::seconds(20);
        HubHarness harness(HostChoiceSettings(milliseconds(0)));
        const ConnectionId host = AskForRoom(harness, kAsked, true);

        const ConnectionId browser = harness.Connect();
        harness.List(browser);
        const ReceivedMessage& list = Require(harness.Client(browser).Last(RoomMessageTypes::kRooms));
        const Optional<JsonView> rooms = list.Find("rooms");
        ASSERT_TRUE(rooms && rooms->IsArray() && rooms->Size() == 1);
        EXPECT_EQ(GetParamInt(ItemAt(*rooms, 0), "turnLimitMs"), Millis(kAsked));

        harness.JoinByName(browser, harness.Client(host).roomCode, "Bob");
        EXPECT_EQ(LobbyLimit(harness, browser), Millis(kAsked));
        harness.Start(host);
        EXPECT_EQ(LobbyLimit(harness, browser), Millis(kAsked));
    }

}  // namespace BECore::Tests
