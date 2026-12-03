#pragma once

#include <BECore/Rooms/RoomTestTickets.h>
#include <BECore/Rooms/TestClient.h>
#include <RoomServer/DemoCardGame.h>
#include <RoomStore/MemoryRoomStore.h>
#include <RoomStore/RoomStoreRun.h>
#include <deque>

namespace BECore::Tests {

    /// A demo game that is over as soon as it starts
    class InstantCardGame : public DemoCardGame {
    public:
        bool IsFinished() const override {
            return true;
        }
    };

    /// A demo game whose result is an object that is never closed
    class BrokenResultCardGame : public DemoCardGame {
    public:
        bool WriteMatchResult(JsonWriter& result) const override {
            result.BeginObject();
            return true;
        }
    };

    /// A demo game that refuses to start while @p refuse is true
    class RefusingCardGame : public DemoCardGame {
    public:
        explicit RefusingCardGame(const bool& refuse) : _refuse(refuse) {}

        std::expected<void, ControlError> Start(uint64_t seed, JsonView options) override {
            if (_refuse) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "not now"));
            }
            return DemoCardGame::Start(seed, options);
        }

    private:
        const bool& _refuse;
    };

    /**
     * @brief A hub with accounts and records over a MemoryRoomStore. The requests wait in `pending` until the test runs them.
     *
     * Games, all of four seats with the demo record rule unless said otherwise: `cards`, `plain` (no rule), `instant` (InstantCardGame),
     * `broken` (BrokenResultCardGame), `refusing` (RefusingCardGame over `refuseStart`)
     */
    class RecordHub {
    public:
        static constexpr int64_t kUnixNow = 1700000000;
        static constexpr int64_t kTicketSeconds = 120;

        explicit RecordHub(RoomHubSettings settings = HubHarness::MakeSettings(), bool records = true)
            : harness(settings, false, MakeSequence(42), [this](HubHarness&, SeatedGameRegistry& target) { Register(target); }) {
            harness.Hub().EnableAccounts(RoomTicketVerifier(String(kTestTicketSecret), [] { return kUnixNow; }));
            if (records) {
                harness.Hub().EnableRecords([this](RoomRecordRequest request) {
                    submitted.push_back(request);
                    pending.push_back(std::move(request));
                });
            }
        }

        [[nodiscard]] static String Ticket(StringView account) {
            return MakeTestTicket(account, kUnixNow + kTicketSeconds);
        }

        /// A new connection that creates a room of @p game, with a ticket of @p account unless that is empty
        ConnectionId Host(StringView account = {}, StringView game = "cards") {
            const ConnectionId id = harness.Connect();
            CreateRoomMessage message{String(game), String("Ann")};
            if (!account.empty()) {
                message.ticket = Ticket(account);
            }
            harness.Send(id, message);
            return id;
        }

        /// A new connection that joins the room of @p host
        ConnectionId Guest(ConnectionId host, StringView account = {}) {
            const ConnectionId id = harness.Connect();
            JoinRoomMessage message;
            message.code = harness.Client(host).roomCode;
            message.name = "Bob";
            if (!account.empty()) {
                message.ticket = Ticket(account);
            }
            harness.Send(id, message);
            return id;
        }

        /// Runs the oldest request that waits against the store and brings its result to the hub. False when none waits
        bool RunOne() {
            if (pending.empty()) {
                return false;
            }
            const RoomRecordRequest request = std::move(pending.front());
            pending.pop_front();
            const RoomStoreRun run = RunRoomRecordRequest(store, *registry, request);
            EXPECT_TRUE(run.result.ok) << run.error.code.c_str() << ": " << run.error.message.c_str();
            harness.Hub().OnRecordResult(run.result, harness.Now());
            return true;
        }

        void Run() {
            while (RunOne()) {
            }
        }

        /// Answers the oldest request that waits as a storage that cannot be reached does
        void FailOne() {
            ASSERT_FALSE(pending.empty());
            const RoomRecordRequest request = std::move(pending.front());
            pending.pop_front();
            RoomRecordResult result;
            result.id = request.id;
            result.op = request.op;
            result.connection = request.connection;
            result.game = request.game;
            result.account = request.account;
            harness.Hub().OnRecordResult(result, harness.Now());
        }

        /// The matches of every Apply the hub has submitted
        [[nodiscard]] Vector<SeatedMatch> Applied() const {
            Vector<SeatedMatch> matches;
            for (const RoomRecordRequest& request : submitted) {
                if (request.op == RoomRecordOp::Apply) {
                    matches.push_back(request.match);
                }
            }
            return matches;
        }

        /// The number beside each seat of the last `lobby` the connection was sent
        [[nodiscard]] Vector<Optional<int64_t>> Numbers(ConnectionId id) {
            Vector<Optional<int64_t>> numbers;
            const ReceivedMessage* message = harness.Client(id).Last(RoomMessageTypes::kLobby);
            const auto parsed = ParseServerMessage(message ? StringView(message->text) : StringView());
            const auto* lobby = parsed ? std::get_if<LobbyMessage>(&*parsed) : nullptr;
            if (!lobby) {
                ADD_FAILURE() << "no lobby";
                return numbers;
            }
            for (const LobbySeat& seat : lobby->seats) {
                numbers.push_back(seat.number);
            }
            return numbers;
        }

        /// The last `record` the connection was sent, as a client reads it
        [[nodiscard]] Optional<RecordMessage> LastRecord(ConnectionId id) {
            const ReceivedMessage* message = harness.Client(id).Last(RoomMessageTypes::kRecord);
            if (!message) {
                return std::nullopt;
            }
            auto parsed = ParseServerMessage(StringView(message->text));
            auto* record = parsed ? std::get_if<RecordMessage>(&*parsed) : nullptr;
            return record ? Optional<RecordMessage>(std::move(*record)) : std::nullopt;
        }

        const SeatedGameRegistry* registry = nullptr;
        bool refuseStart = false;
        MemoryRoomStore store;
        std::deque<RoomRecordRequest> pending;
        /// Every request the hub has submitted, in order
        Vector<RoomRecordRequest> submitted;
        HubHarness harness;

    private:
        void Register(SeatedGameRegistry& target) {
            registry = &target;
            const auto add = [&target](StringView name, SeatedGameFactory factory, bool keepsRecords = true) {
                EXPECT_TRUE(target.Register(SeatedGameInfo{String(name), DemoCardGame::kSeatCount}, std::move(factory), keepsRecords ? SeatedRecordRule(&ApplyDemoCardRecords) : SeatedRecordRule()));
            };
            add("cards", [] { return MakeUnique<DemoCardGame>(); });
            add("plain", [] { return MakeUnique<DemoCardGame>(); }, false);
            add("instant", [] { return MakeUnique<InstantCardGame>(); });
            add("broken", [] { return MakeUnique<BrokenResultCardGame>(); });
            add("refusing", [this] { return MakeUnique<RefusingCardGame>(refuseStart); });
        }
    };

}  // namespace BECore::Tests
