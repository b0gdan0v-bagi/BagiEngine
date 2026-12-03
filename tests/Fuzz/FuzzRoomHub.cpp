#include <BECore/Control/ControlParams.h>
#include <BECore/Rooms/WireJudge.h>
#include <Common/JsonDoc.h>
#include <Fuzz/FuzzRoomInput.h>
#include <Fuzz/FuzzRoomRecords.h>
#include <Fuzz/FuzzTargets.h>
#include <RoomServer/DemoCardGame.h>
#include <Rooms/RoomCode.h>
#include <Rooms/RoomHub.h>
#include <Rooms/RoomProtocol.h>

namespace BECore::Fuzz {

    namespace {

        using namespace RoomHubInput;

        /// After the stream: everyone is gone and this much time passes in each of a few ticks, which is more than every timeout of the hub together
        constexpr std::chrono::hours kFinalStep{2};
        constexpr int kFinalTicks = 3;

        /// The `turnLimitMs` of a `lobby` or of a listing: 0 when it names none; a named one is a limit
        int64_t ReadTurnLimit(JsonView message) {
            if (!FindParam(message, "turnLimitMs")) {
                return 0;
            }
            const auto limit = GetParamInt(message, "turnLimitMs");
            FUZZ_CHECK(limit && *limit > 0 && *limit <= std::chrono::milliseconds(RoomLimits::kMaxTurnLimit).count());
            return *limit;
        }

        bool IsHexDigit(char letter) {
            return (letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'f');
        }

        bool IsWordLetter(char letter) {
            return IsHexDigit(letter) || (letter >= 'g' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') || letter == '_';
        }

        /// The runs of exactly kTokenLength lower-case hexadecimal digits that are whole words in @p text: what could be a reconnect token
        Vector<String> FindTokenLikeWords(StringView text) {
            Vector<String> found;
            for (size_t at = 0; at < text.size();) {
                if (!IsWordLetter(text[at])) {
                    ++at;
                    continue;
                }
                size_t end = at;
                bool allHex = true;
                while (end < text.size() && IsWordLetter(text[end])) {
                    allHex = allHex && IsHexDigit(text[end]);
                    ++end;
                }
                if (allHex && end - at == RoomLimits::kTokenLength) {
                    found.emplace_back(text.data() + at, end - at);
                }
                at = end;
            }
            return found;
        }

        /// What the target knows of one connection from what the hub sent it and what it sent the hub
        struct ConnectionModel {
            bool open = false;
            String lastSent;
            String room;  ///< From `joined`, until `left`; empty when none
            int joinedSeat = -1;
            int viewSeat = -1;        ///< The seat of the last `view` (-1 before the first)
            int64_t turnLimitMs = 0;  ///< What the last `lobby` of the room named; 0 when none
            bool askedForSeat = false;
            bool askedToDelete = false;  ///< Sent a `delete_account` since it opened
            Vector<String> ownTokens;
        };

        /// Whether the last text of a connection, as the hub read it, asked for a new member with a ticket; none when it asked for no new member
        Optional<bool> ShowsATicket(StringView lastSent) {
            const auto parsed = ParseClientMessage(lastSent, kMaxMessageBytes);
            if (!parsed) {
                return std::nullopt;
            }
            if (const auto* create = std::get_if<CreateRoomMessage>(&*parsed)) {
                return !create->ticket.empty();
            }
            const auto* join = std::get_if<JoinRoomMessage>(&*parsed);
            if (join == nullptr || join->IsReconnect()) {
                return std::nullopt;
            }
            return !join->ticket.empty();
        }

        /// What the last text of a connection, as the hub read it, said about listing the room: none when it was no create_room
        Optional<bool> AsksToListTheRoom(StringView lastSent) {
            const auto parsed = ParseClientMessage(lastSent, kMaxMessageBytes);
            const auto* create = parsed ? std::get_if<CreateRoomMessage>(&*parsed) : nullptr;
            if (create == nullptr) {
                return std::nullopt;
            }
            return create->isPublic;
        }

        class HubRun {
        public:
            HubRun() : _hub(_registry, MakeSettings(), MakeRandom(), MakeSink()) {
                const bool registered = RegisterDemoGame(_registry);
                FUZZ_CHECK(registered);
                _hub.EnableAccounts(MakeVerifier(_now));
                _records.Enable(_hub);
            }

            void Apply(Op op, uint8_t number, uint16_t length, StringView text) {
                const ConnectionId id = ConnectionOf(number);
                switch (op) {
                    case Op::Message: {
                        ConnectionModel& connection = _connections[id];
                        connection.lastSent.assign(text.data(), text.size());
                        connection.askedForSeat = connection.askedForSeat || text.find("choose_seat") != StringView::npos;
                        const auto parsed = ParseClientMessage(text, kMaxMessageBytes);
                        connection.askedToDelete = connection.askedToDelete || (parsed && std::holds_alternative<DeleteAccountMessage>(*parsed));
                        _hub.OnMessage(id, text, _now);
                        break;
                    }
                    case Op::Connect: {
                        ConnectionModel& connection = _connections[id];
                        if (connection.open) {
                            return;  // a transport never reuses a number while it is alive
                        }
                        connection = ConnectionModel{};
                        connection.open = true;
                        _hub.OnConnected(id, _now);
                        break;
                    }
                    case Op::Disconnect:
                        _connections[id].open = false;
                        _hub.OnDisconnected(id, _now);
                        break;
                    case Op::Tick:
                        _now += std::chrono::milliseconds(length);
                        _hub.Tick(_now);
                        _records.OnTick(static_cast<Delivery>(number % EnumUtils<Delivery>::Count()), _hub, _now);
                        break;
                }
                _records.AnswerUnlessHeld(_hub, _now);
                CheckState();
            }

            /// Everyone leaves and a long time passes: nothing may be left in the hub
            void Finish() {
                for (auto& [id, connection] : _connections) {
                    if (connection.open) {
                        connection.open = false;
                        _hub.OnDisconnected(id, _now);
                    }
                }
                for (int tick = 0; tick < kFinalTicks; ++tick) {
                    _now += kFinalStep;
                    _hub.Tick(_now);
                }
                // The matches of the rooms that closed, and whatever was held, answered when everybody is gone
                _records.OnTick(Delivery::Release, _hub, _now);
                _records.AnswerUnlessHeld(_hub, _now);
                FUZZ_CHECK(_hub.GetConnectionCount() == 0);
                FUZZ_CHECK(_hub.GetRoomCount() == 0);
            }

        private:
            HubSink MakeSink() {
                HubSink sink;
                sink.send = [this](ConnectionId id, String text) { Judge(id, text); };
                sink.close = [this](ConnectionId id, String reason) {
                    FUZZ_CHECK(!reason.empty());
                    ConnectionModel& connection = _connections[id];
                    connection.open = false;
                    connection.room.clear();
                };
                return sink;
            }

            /// Called for every text the hub sends: the properties of a message to one connection
            void Judge(ConnectionId id, const String& text) {
                ConnectionModel& connection = _connections[id];
                // Nothing for a connection that is gone, the late answer of the storage included
                FUZZ_CHECK(connection.open);

                const Tests::JsonDoc parsed(text);
                FUZZ_CHECK(parsed.IsParsed() && parsed.Root().IsObject());
                FUZZ_CHECK(GetParamInt(parsed.Root(), "v") == Optional<int64_t>(kRoomProtocolVersion));
                const auto type = GetParamString(parsed.Root(), "type");
                FUZZ_CHECK(type.has_value() && !type->empty());

                if (*type == RoomMessageTypes::kJoined) {
                    OnJoined(connection, parsed.Root());
                } else if (*type == RoomMessageTypes::kLobby) {
                    connection.turnLimitMs = ReadTurnLimit(parsed.Root());
                } else if (*type == RoomMessageTypes::kView) {
                    OnView(connection, parsed.Root());
                } else if (*type == RoomMessageTypes::kRooms) {
                    OnRooms(connection, parsed.Root());
                } else if (*type == RoomMessageTypes::kRecord || *type == RoomMessageTypes::kAccountDeleted) {
                    FUZZ_CHECK(ParseServerMessage(text).has_value());
                    // The answer to a deletion goes to a connection that asked for one, not to a later one of its number
                    FUZZ_CHECK(*type == RoomMessageTypes::kRecord || connection.askedToDelete);
                } else if (*type == RoomMessageTypes::kLeft) {
                    connection.room.clear();
                    connection.joinedSeat = -1;
                    connection.viewSeat = -1;
                    connection.turnLimitMs = 0;
                }

                // A secret goes to its owner only: a token in a text is one the connection holds or one it sent itself (an error may repeat what the sender wrote)
                for (const String& word : FindTokenLikeWords(text)) {
                    const bool own = std::find(connection.ownTokens.begin(), connection.ownTokens.end(), word) != connection.ownTokens.end();
                    FUZZ_CHECK(own || connection.lastSent.find(word) != String::npos);
                }

                // No message names an account, which the hub reads out of the tickets (an error may repeat what the sender wrote)
                for (const StringView account : {Tests::kTestAccount, Tests::kOtherTestAccount}) {
                    FUZZ_CHECK(StringView(text).find(account) == StringView::npos || StringView(connection.lastSent).find(account) != StringView::npos);
                }

                // A card the connection may not know: the judge of the socket scenarios, on the text alone
                const int seat = connection.viewSeat >= 0 ? connection.viewSeat : connection.joinedSeat;
                const auto leaked = Tests::FindLeakedCardIds(text, seat);
                for (const auto& card : leaked) {
                    // An error that quotes the card the client itself sent tells it nothing
                    FUZZ_CHECK(*type == RoomMessageTypes::kError && connection.lastSent.find(card.c_str()) != String::npos);
                }
            }

            void OnJoined(ConnectionModel& connection, JsonView message) {
                const auto room = GetParamString(message, "room");
                const auto token = GetParamString(message, "token");
                const auto player = GetParamInt(message, "player");
                const auto seat = GetParamInt(message, "seat");
                FUZZ_CHECK(room && token && player && seat);
                FUZZ_CHECK(IsWellFormedToken(*token));
                FUZZ_CHECK(*seat >= 0 && *seat < DemoCardGame::kSeatCount);

                // A token names one member of one room, wherever it is told again; only the owner, who sent it, gets it again
                const String member = Format("{}/{}", *room, *player);
                const auto known = _tokenOwners.find(*token);
                if (known == _tokenOwners.end()) {
                    _tokenOwners.emplace(*token, member);
                } else {
                    FUZZ_CHECK(known->second == member);
                    FUZZ_CHECK(connection.lastSent.find(*token) != String::npos);
                }
                // A new member has an account exactly when it showed a ticket: a ticket that is refused admits nobody, as a guest either
                if (const auto showed = ShowsATicket(connection.lastSent)) {
                    FUZZ_CHECK(GetParamBool(message, "account").value_or(false) == *showed);
                }
                // The answer to a create_room is the only way a code becomes listable, and only when it asked for it (a code can come round again for a private room)
                if (const auto listed = AsksToListTheRoom(connection.lastSent)) {
                    if (*listed) {
                        _publicRooms.insert(*room);
                    } else {
                        _publicRooms.erase(*room);
                    }
                }
                connection.room = *room;
                connection.joinedSeat = static_cast<int>(*seat);
                connection.viewSeat = -1;
                connection.turnLimitMs = 0;
                connection.askedForSeat = false;
                connection.ownTokens.push_back(*token);
            }

            /// A list goes to a connection in no room, holds only rooms that their host made public (a private code is told to its members and nobody else), and
            /// nothing the hub could not offer: the cap, a free seat, a lobby (the demo game lists no started room)
            void OnRooms(const ConnectionModel& connection, JsonView message) {
                FUZZ_CHECK(connection.room.empty());
                FUZZ_CHECK(GetParamString(message, "game") == Optional<String>("demo"));
                const Optional<JsonView> rooms = FindParam(message, "rooms");
                FUZZ_CHECK(rooms && rooms->IsArray() && rooms->Size() <= RoomLimits::kMaxListedRooms);
                HashSet<String> seen;
                for (const JsonView entry : rooms->Items()) {
                    const auto code = GetParamString(entry, "room");
                    const auto taken = GetParamInt(entry, "taken");
                    const auto seats = GetParamInt(entry, "seats");
                    FUZZ_CHECK(code && taken && seats);
                    FUZZ_CHECK(_publicRooms.find(*code) != _publicRooms.end());
                    FUZZ_CHECK(_hub.HasRoom(*code));
                    FUZZ_CHECK(seen.insert(*code).second);
                    FUZZ_CHECK(*seats == DemoCardGame::kSeatCount);
                    FUZZ_CHECK(*taken >= 0 && *taken < *seats);
                    FUZZ_CHECK(GetParamString(entry, "host").has_value());
                    FUZZ_CHECK(GetParamBool(entry, "started") == Optional<bool>(false));
                    ReadTurnLimit(entry);
                }
            }

            void OnView(ConnectionModel& connection, JsonView message) {
                const auto seat = GetParamInt(message, "seat");
                FUZZ_CHECK(seat && *seat >= 0 && *seat < DemoCardGame::kSeatCount);
                const int viewSeat = static_cast<int>(*seat);
                // The seat of a member moves only by its own `choose_seat`, and not at all once the game has started
                if (connection.viewSeat >= 0) {
                    FUZZ_CHECK(viewSeat == connection.viewSeat);
                } else if (!connection.askedForSeat) {
                    FUZZ_CHECK(viewSeat == connection.joinedSeat);
                }
                connection.viewSeat = viewSeat;
                // A time is told exactly to a seat that has something to do in a room with a limit, and is never more than a turn of that room has
                const Optional<JsonView> actions = FindParam(message, "actions");
                FUZZ_CHECK(actions && actions->IsArray());
                const Optional<JsonView> timeLeft = FindParam(message, "timeLeftMs");
                FUZZ_CHECK(timeLeft.has_value() == (connection.turnLimitMs > 0 && actions->Size() > 0));
                if (timeLeft) {
                    const auto left = GetParamInt(message, "timeLeftMs");
                    FUZZ_CHECK(left && *left >= 0 && *left <= connection.turnLimitMs);
                }
            }

            /// After every operation: what the hub counts agrees with what the transport was told
            void CheckState() {
                size_t open = 0;
                for (const auto& [id, connection] : _connections) {
                    open += connection.open ? 1 : 0;
                    if (connection.open && !connection.room.empty()) {
                        FUZZ_CHECK(_hub.HasRoom(connection.room));  // a member of a room that is gone was told `left`
                    }
                }
                FUZZ_CHECK(_hub.GetConnectionCount() == open);
                FUZZ_CHECK(_hub.GetConnectionCount() <= kMaxConnections);
                FUZZ_CHECK(_hub.GetRoomCount() <= kMaxRooms);
            }

            // The registry first (the hub keeps a reference), the hub last
            SeatedGameRegistry _registry;
            Map<ConnectionId, ConnectionModel> _connections;
            HashMap<String, String> _tokenOwners;
            HashSet<String> _publicRooms;  ///< The codes that were answered to a create_room with "public":true
            RoomTime _now = kStartTime;
            FuzzRoomRecords _records{_registry};
            RoomHub _hub;
        };

    }  // namespace

    void FuzzRoomHub(const uint8_t* data, size_t size) {
        HubRun run;
        size_t at = 0;
        for (size_t operation = 0; operation < kMaxOperations && at + kOperationHeaderBytes <= size; ++operation) {
            const auto op = static_cast<Op>(data[at] & kOpMask);
            const auto number = static_cast<uint8_t>(data[at] >> kConnectionShift);
            const auto length = static_cast<uint16_t>(data[at + 1] | (data[at + 2] << 8));
            at += kOperationHeaderBytes;

            StringView text;
            if (op == Op::Message) {
                const size_t textBytes = std::min<size_t>(length, size - at);
                text = StringView(reinterpret_cast<const char*>(data + at), textBytes);
                at += textBytes;
            }
            run.Apply(op, number, length, text);
        }
        run.Finish();
    }

}  // namespace BECore::Fuzz
