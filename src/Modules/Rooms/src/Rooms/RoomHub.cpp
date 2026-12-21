#include "RoomHub.h"

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/ScratchArena.h>
#include <Rooms/RoomCode.h>
#include <Rooms/RoomErrors.h>

namespace BECore {

    namespace {

        /// How many room codes MakeUnusedRoomCode draws before it gives up: a constant RandomFn must not hang the server
        constexpr int kMaxCodeAttempts = 16;

        /// Tokens per second of a bucket that gives one back per @p refill (none for a refill of zero)
        double RefillRate(std::chrono::milliseconds refill) {
            return refill.count() > 0 ? 1000.0 / static_cast<double>(refill.count()) : 0.0;
        }

        bool IsJoinGuess(StringView code) {
            return code == RoomErrors::kUnknownRoom || code == RoomErrors::kBadToken;
        }

        /// The turn limit of a new room whose host asked for @p asked (`create_room.turnLimitMs`): the server's when it asked nothing, else the
        /// asked one, or the refusal when @p settings do not let a host have it (RoomHubSettings::maxHostTurnLimit has the rules)
        std::expected<std::chrono::milliseconds, ControlError> ResolveTurnLimit(const RoomHubSettings& settings, Optional<std::chrono::milliseconds> asked) {
            constexpr std::chrono::milliseconds kNone{0};
            if (!asked) {
                return settings.timings.turnLimit;
            }
            if (settings.maxHostTurnLimit <= kNone) {
                return std::unexpected(MakeControlError(RoomErrors::kTurnLimitRefused, "This server sets the turn limit itself: ask for none of your own"));
            }
            const bool mayHaveNone = settings.maxHostTurnLimit >= RoomLimits::kMaxTurnLimit || settings.timings.turnLimit <= kNone;
            const bool allowed = *asked == kNone ? mayHaveNone : *asked >= settings.minHostTurnLimit && *asked <= settings.maxHostTurnLimit;
            if (!allowed) {
                return std::unexpected(MakeControlError(RoomErrors::kTurnLimitRefused, Format("This server takes a turn limit from {} to {} ms{}", settings.minHostTurnLimit.count(),
                                                                                              settings.maxHostTurnLimit.count(), mayHaveNone ? ", or 0 for none" : "")));
            }
            return *asked;
        }

    }  // namespace

    RoomHub::RoomHub(const SeatedGameRegistry& registry, RoomHubSettings settings, RandomFn random, HubSink sink)
        : _registry(registry), _settings(settings), _random(std::move(random)), _sink(std::move(sink)), _serverJoinBudget(settings.serverJoinBurst, RefillRate(settings.serverJoinRefill)) {}

    void RoomHub::EnableAccounts(RoomTicketVerifier verifier) {
        ASSERT(_connections.empty(), "accounts are enabled before the first connection");
        _accounts.emplace(std::move(verifier));
    }

    void RoomHub::EnableRecords(RoomRecordSubmit submit) {
        ASSERT(_connections.empty() && _accounts, "records are enabled after accounts and before the first connection");
        _records = std::move(submit);
    }

    bool RoomHub::KeepsRecordsOf(StringView game) const {
        return _records && _registry.FindRecordRule(game);
    }

    uint64_t RoomHub::SubmitRecordRequest(RoomRecordRequest request) {
        const uint64_t id = ++_recordRequests;
        request.id = id;
        _records(std::move(request));
        return id;
    }

    void RoomHub::SubmitForConnection(ConnectionId id, Connection& connection, RoomRecordRequest request) {
        request.connection = id;
        connection.recordRequest = SubmitRecordRequest(std::move(request));
    }

    void RoomHub::ReadNumber(const Room& room, const Optional<RoomTicketClaims>& claims) {
        if (!claims || !KeepsRecordsOf(room.GetGameInfo().name)) {
            return;
        }
        RoomRecordRequest request;
        request.op = RoomRecordOp::Read;
        request.game = room.GetGameInfo().name;
        request.account = claims->account;
        SubmitRecordRequest(std::move(request));
    }

    void RoomHub::SettleMatch(RoomEntry& entry) {
        // Only a room of a hub that keeps records has a match to give
        Optional<SeatedMatch> match = entry.room->TakeMatch();
        if (!match) {
            return;
        }
        RoomRecordRequest request;
        request.op = RoomRecordOp::Apply;
        request.game = entry.room->GetGameInfo().name;
        request.match = std::move(*match);
        SubmitRecordRequest(std::move(request));
    }

    void RoomHub::OnRecordResult(const RoomRecordResult& result, RoomTime now) {
        if (result.ok && result.op != RoomRecordOp::Delete) {
            for (auto& [code, entry] : _rooms) {
                Room& room = *entry->room;
                if (room.GetGameInfo().name != result.game) {
                    continue;
                }
                for (const RoomAccountRecord& record : result.records) {
                    room.SetAccountNumber(record.account, record.record.number);
                }
                Flush(*entry, now);
            }
        }
        // Both have to match: what a connection that is gone asked for goes to nobody, whoever has its number now
        if (const auto found = _connections.find(result.connection); found != _connections.end() && found->second.recordRequest == result.id) {
            found->second.recordRequest = 0;
            AnswerRecordRequest(result.connection, result);
        }
        if (result.ok && result.op == RoomRecordOp::Apply) {
            PushRecords(result.game, Span<const RoomAccountRecord>(result.records.data(), result.records.size()));
        }
    }

    void RoomHub::AnswerRecordRequest(ConnectionId id, const RoomRecordResult& result) {
        const bool deletion = result.op == RoomRecordOp::Delete;
        if (!result.ok) {
            SendError(id, RoomErrors::kStorageUnavailable, "The records cannot be reached now: try again later", deletion ? RoomMessageTypes::kDeleteAccount : RoomMessageTypes::kGetRecord);
            return;
        }
        _sendScratch.clear();
        if (deletion) {
            AppendAccountDeletedMessage(_sendScratch);
        } else {
            AppendRecordMessage(_sendScratch, result.game, result.records.empty() ? SeatedRecord{} : result.records.front().record);
        }
        SendText(id, _sendScratch);
    }

    void RoomHub::PushRecords(StringView game, Span<const RoomAccountRecord> records) {
        for (const RoomAccountRecord& record : records) {
            _broadcastIds.clear();
            for (const auto& [code, entry] : _rooms) {
                if (StringView(entry->room->GetGameInfo().name) != game) {
                    continue;
                }
                for (const ConnectionId id : entry->connections) {
                    const auto found = _connections.find(id);
                    if (found != _connections.end() && entry->room->GetAccountOf(found->second.player) == StringView(record.account)) {
                        _broadcastIds.push_back(id);
                    }
                }
            }
            if (_broadcastIds.empty()) {
                continue;
            }
            _sendScratch.clear();
            AppendRecordMessage(_sendScratch, game, record.record);
            SendTextToMany(_broadcastIds, _sendScratch);
        }
    }

    std::expected<Optional<RoomTicketClaims>, ControlError> RoomHub::CheckTicket(StringView ticket) {
        if (!_accounts || ticket.empty()) {
            return Optional<RoomTicketClaims>();
        }
        auto claims = _accounts->Check(ticket);
        if (!claims) {
            return std::unexpected(std::move(claims.error()));
        }
        return Optional<RoomTicketClaims>(std::move(*claims));
    }

    std::expected<RoomMemberJoined, ControlError> RoomHub::AdmitMember(Room& room, StringView name, const Optional<RoomTicketClaims>& claims) {
        auto joined = room.AddMember(name, claims ? StringView(claims->account) : StringView());
        if (joined && claims) {
            _accounts->Redeem(*claims);
        }
        return joined;
    }

    bool RoomHub::HasRoom(StringView code) const {
        return _rooms.find(code) != _rooms.end();
    }

    RoomHub::RoomEntry* RoomHub::FindRoom(StringView code) {
        const auto found = _rooms.find(code);
        return found == _rooms.end() ? nullptr : found->second.get();
    }

    void RoomHub::SendText(ConnectionId id, const String& text) {
        if (_sink.send) {
            _sink.send(id, text);
        }
    }

    void RoomHub::SendTextToMany(Span<const ConnectionId> ids, const String& text) {
        if (ids.empty()) {
            return;
        }
        // One recipient: a shared frame would cost more than the copy `send` makes
        if (_sink.broadcast && ids.size() > 1) {
            _sink.broadcast(ids, text);
            return;
        }
        for (const ConnectionId id : ids) {
            SendText(id, text);
        }
    }

    void RoomHub::SendError(ConnectionId id, StringView code, StringView message, StringView ref) {
        _sendScratch.clear();
        AppendErrorMessage(_sendScratch, code, message, ref);
        SendText(id, _sendScratch);
    }

    void RoomHub::SendError(ConnectionId id, const ControlError& error, StringView ref) {
        SendError(id, StringView(error.code), StringView(error.message), ref);
    }

    bool RoomHub::JoinBudgetOpen(const Connection& connection, RoomTime now) const {
        if (!_serverJoinBudget.CanTake(now)) {
            return false;
        }
        if (connection.address.empty()) {
            return true;
        }
        const auto found = _addresses.find(connection.address);
        return found == _addresses.end() || found->second.joinBudget.CanTake(now);
    }

    void RoomHub::SpendJoinBudget(const Connection& connection, RoomTime now) {
        _serverJoinBudget.Spend(now);
        if (connection.address.empty()) {
            return;
        }
        if (const auto found = _addresses.find(connection.address); found != _addresses.end()) {
            found->second.joinBudget.Spend(now);
        }
    }

    size_t RoomHub::CountRoomsOf(StringView address) const {
        size_t count = 0;
        for (const auto& [code, entry] : _rooms) {
            count += entry->address == address ? 1 : 0;
        }
        return count;
    }

    void RoomHub::FailJoin(ConnectionId id, Connection& connection, const ControlError& error, RoomTime now, bool spendBudget) {
        if (spendBudget) {
            SpendJoinBudget(connection, now);
        }
        SendError(id, error, RoomMessageTypes::kJoinRoom);
        if (++connection.failedJoinsInRow >= _settings.maxFailedJoinsInRow) {
            CloseConnection(id, RoomCloseReasons::kTooManyFailedJoins, now);
        }
    }

    void RoomHub::OnConnected(ConnectionId connection, RoomTime now, StringView address) {
        if (_connections.size() >= _settings.maxConnections || _connections.find(connection) != _connections.end()) {
            if (_sink.close) {
                _sink.close(connection, String(RoomCloseReasons::kServerFull));
            }
            return;
        }
        Connection created;
        created.limiter = RateLimiter(_settings.rateBurst, _settings.ratePerSecond);
        created.listLimiter = RateLimiter(_settings.listBurst, RefillRate(_settings.listRefill));
        created.recordLimiter = RateLimiter(_settings.recordBurst, RefillRate(_settings.recordRefill));
        created.lastActivity = now;
        if (!address.empty()) {
            created.address = String(address);
            AddressState& state = _addresses.try_emplace(created.address, AddressState{RateLimiter(_settings.addressJoinBurst, RefillRate(_settings.addressJoinRefill)), 0}).first->second;
            ++state.connections;
        }
        _connections.emplace(connection, std::move(created));
    }

    void RoomHub::OnDisconnected(ConnectionId connection, RoomTime now) {
        DropConnection(connection, now);
    }

    void RoomHub::Detach(ConnectionId id, Connection& connection) {
        if (RoomEntry* entry = FindRoom(connection.roomCode)) {
            const auto found = eastl::find(entry->connections.begin(), entry->connections.end(), id);
            if (found != entry->connections.end()) {
                entry->connections.erase(found);
            }
        }
        connection.roomCode.clear();
        connection.player = 0;
        connection.sentLobbyRevision = 0;
        connection.sentView = false;
        connection.sentGameVersion = 0;
        connection.sentSeat = -1;
    }

    void RoomHub::DropConnection(ConnectionId id, RoomTime now) {
        const auto found = _connections.find(id);
        if (found == _connections.end()) {
            return;
        }
        const String code = found->second.roomCode;
        const PlayerId player = found->second.player;
        if (const auto address = _addresses.find(found->second.address); address != _addresses.end() && address->second.connections > 0) {
            --address->second.connections;
        }
        Detach(id, found->second);
        _connections.erase(found);
        RoomEntry* entry = FindRoom(code);
        if (!entry) {
            return;
        }
        if (entry->room->GetPhase() == RoomPhase::Lobby) {
            entry->room->RemoveMember(player);
        } else {
            entry->room->MarkAway(player, now);
        }
        if (!CloseIfDone(code, now)) {
            Flush(*entry, now);
        }
    }

    void RoomHub::CloseConnection(ConnectionId id, StringView reason, RoomTime now) {
        DropConnection(id, now);
        if (_sink.close) {
            _sink.close(id, String(reason));
        }
    }

    void RoomHub::OnMessage(ConnectionId id, StringView text, RoomTime now) {
        const auto found = _connections.find(id);
        if (found == _connections.end()) {
            return;
        }
        Connection& connection = found->second;

        if (!connection.limiter.TryTake(now)) {
            SendError(id, RoomErrors::kRateLimited, "Too many messages: slow down", {});
            if (++connection.rateLimitedInRow >= _settings.maxRateLimitedInRow) {
                CloseConnection(id, RoomCloseReasons::kRateLimited, now);
            }
            return;
        }
        connection.rateLimitedInRow = 0;

        auto parsed = ParseClientMessage(_tape, text, _settings.maxMessageBytes);
        if (!parsed) {
            // Only `join_room` can give these two at parse time: a code or a token that cannot exist is a guess. It is answered as
            // it is (unknown_room / bad_token, not rate_limited) even when the budgets are empty, and spends a token if one is left
            if (IsJoinGuess(parsed.error().code)) {
                connection.lastActivity = now;
                FailJoin(id, connection, parsed.error(), now);
            } else {
                SendError(id, parsed.error(), {});
            }
            return;
        }
        const ClientMessage& message = *parsed;
        // A ping keeps the transport alive but does not keep an idle connection that is in no room open
        if (!std::holds_alternative<PingMessage>(message)) {
            connection.lastActivity = now;
            if (RoomEntry* entry = FindRoom(connection.roomCode)) {
                entry->lastActivity = now;
            }
        }

        std::visit(
            [&](const auto& typed) {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, CreateRoomMessage>) {
                    HandleCreate(id, connection, typed, now);
                } else if constexpr (std::is_same_v<T, JoinRoomMessage>) {
                    HandleJoin(id, connection, typed, now);
                } else if constexpr (std::is_same_v<T, ChooseSeatMessage>) {
                    HandleChooseSeat(id, connection, typed, now);
                } else if constexpr (std::is_same_v<T, StartMessage>) {
                    HandleStart(id, connection, now);
                } else if constexpr (std::is_same_v<T, ActionMessage>) {
                    HandleAction(id, connection, typed, now);
                } else if constexpr (std::is_same_v<T, LeaveMessage>) {
                    HandleLeave(id, connection, now);
                } else if constexpr (std::is_same_v<T, ListRoomsMessage>) {
                    HandleList(id, connection, typed, now);
                } else if constexpr (std::is_same_v<T, GetRecordMessage>) {
                    HandleGetRecord(id, connection, typed, now);
                } else if constexpr (std::is_same_v<T, DeleteAccountMessage>) {
                    HandleDeleteAccount(id, connection, typed, now);
                } else {
                    static_assert(std::is_same_v<T, PingMessage>, "a new client message needs its handler");
                    _sendScratch.clear();
                    AppendPongMessage(_sendScratch);
                    SendText(id, _sendScratch);
                }
            },
            message);
    }

    String RoomHub::MakeUnusedRoomCode() {
        for (int attempt = 0; attempt < kMaxCodeAttempts; ++attempt) {
            String code = GenerateRoomCode(_random);
            if (!HasRoom(code)) {
                return code;
            }
        }
        return {};
    }

    void RoomHub::HandleCreate(ConnectionId id, Connection& connection, const CreateRoomMessage& message, RoomTime now) {
        const StringView ref = RoomMessageTypes::kCreateRoom;
        if (!connection.roomCode.empty()) {
            SendError(id, RoomErrors::kAlreadyInRoom, "You are already in a room: leave it first", ref);
            return;
        }
        const Optional<SeatedGameInfo> info = _registry.Find(message.game);
        if (!info) {
            SendError(id, RoomErrors::kUnknownGame, "No such game", ref);
            return;
        }
        const auto turnLimit = ResolveTurnLimit(_settings, message.turnLimit);
        if (!turnLimit) {
            SendError(id, turnLimit.error(), ref);
            return;
        }
        if (_settings.maxRoomsPerAddress != 0 && !connection.address.empty() && CountRoomsOf(connection.address) >= _settings.maxRoomsPerAddress) {
            SendError(id, RoomErrors::kTooManyRooms, "Too many rooms from your address", ref);
            return;
        }
        if (_rooms.size() >= _settings.maxRooms) {
            SendError(id, RoomErrors::kTooManyRooms, "The server has no room for another room", ref);
            return;
        }
        const auto claims = CheckTicket(message.ticket);
        if (!claims) {
            SendError(id, claims.error(), ref);
            return;
        }
        String code = MakeUnusedRoomCode();
        if (code.empty()) {
            SendError(id, RoomErrors::kInternalError, "No free room code could be made", ref);
            return;
        }

        const SeatedGameRegistry* registry = &_registry;
        const String gameName = info->name;
        auto entry = MakeUnique<RoomEntry>();
        // One source for the hub and every room, so their draws follow one sequence: a room draws through the hub's function, which
        // outlives the rooms the hub owns.
        const RandomFn* random = &_random;
        RoomTimings timings = _settings.timings;
        timings.turnLimit = *turnLimit;
        entry->room = MakeUnique<Room>(code, *info, [random]() { return (*random)(); }, [registry, gameName]() { return registry->Create(gameName); }, timings);
        entry->creation = ++_roomsCreated;
        entry->options = message.options;
        entry->room->SetLobbyOptions(TapeDocument(message.options));
        entry->room->SetPublic(message.isPublic);
        if (KeepsRecordsOf(info->name)) {
            entry->room->KeepMatchRecord();
        }
        entry->address = connection.address;
        entry->lastActivity = now;
        auto joined = AdmitMember(*entry->room, message.name, *claims);
        if (!joined) {
            SendError(id, joined.error(), ref);
            return;
        }
        connection.roomCode = code;
        connection.player = joined->player;
        connection.failedJoinsInRow = 0;
        entry->connections.push_back(id);
        RoomEntry& stored = *entry;
        _rooms.emplace(code, std::move(entry));

        _sendScratch.clear();
        AppendJoinedMessage(_sendScratch, code, joined->player, joined->token, joined->seat, stored.room->IsHost(joined->player), stored.room->HasAccount(joined->player));
        SendText(id, _sendScratch);
        Flush(stored, now);
        ReadNumber(*stored.room, *claims);
    }

    void RoomHub::HandleList(ConnectionId id, Connection& connection, const ListRoomsMessage& message, RoomTime now) {
        const StringView ref = RoomMessageTypes::kListRooms;
        if (!connection.roomCode.empty()) {
            SendError(id, RoomErrors::kAlreadyInRoom, "You are already in a room: leave it first", ref);
            return;
        }
        const Optional<SeatedGameInfo> info = _registry.Find(message.game);
        if (!info) {
            SendError(id, RoomErrors::kUnknownGame, "No such game", ref);
            return;
        }
        // An empty bucket is no failed join and no reason to close: the general bucket already ends a flood
        if (!connection.listLimiter.TryTake(now)) {
            SendError(id, RoomErrors::kRateLimited, "Too many room lists: wait a moment", ref);
            return;
        }

        // The candidates only live until the answer is written: scratch, sized for every room so it never grows (a growing arena vector keeps its old blocks)
        const ScratchScope scratch;
        ArenaVector<const RoomEntry*> found;
        found.reserve(_rooms.size());
        for (const auto& [code, entry] : _rooms) {
            const Room& room = *entry->room;
            const RoomPhase phase = room.GetPhase();
            const bool listedPhase = phase == RoomPhase::Lobby || (phase == RoomPhase::Playing && info->listsStartedRooms);
            if (room.IsPublic() && listedPhase && room.GetGameInfo().name == info->name && room.GetMemberCount() < static_cast<size_t>(info->seatCount)) {
                found.push_back(entry.get());
            }
        }
        std::ranges::sort(found, [](const RoomEntry* a, const RoomEntry* b) { return a->creation < b->creation; });

        const size_t cap = eastl::min(_settings.maxListedRooms, RoomLimits::kMaxListedRooms);
        RoomListMessage list;
        list.game = info->name;
        list.more = found.size() > cap;
        for (size_t i = 0; i < found.size() && i < cap; ++i) {
            list.rooms.push_back(found[i]->room->GetListing());
        }
        _sendScratch.clear();
        AppendRoomListMessage(_sendScratch, list);
        SendText(id, _sendScratch);
    }

    bool RoomHub::AllowRecordRequest(ConnectionId id, Connection& connection, StringView ref, RoomTime now) {
        if (connection.recordRequest != 0) {
            SendError(id, RoomErrors::kRateLimited, "Wait for the answer to your last request", ref);
            return false;
        }
        if (!connection.recordLimiter.TryTake(now)) {
            SendError(id, RoomErrors::kRateLimited, "Too many record requests: wait a moment", ref);
            return false;
        }
        return true;
    }

    std::expected<String, ControlError> RoomHub::RedeemRecordTicket(StringView ticket) {
        auto claims = _accounts->Check(ticket);
        if (!claims) {
            return std::unexpected(std::move(claims.error()));
        }
        _accounts->Redeem(*claims);
        return std::move(claims->account);
    }

    void RoomHub::HandleGetRecord(ConnectionId id, Connection& connection, const GetRecordMessage& message, RoomTime now) {
        const StringView ref = RoomMessageTypes::kGetRecord;
        if (!_registry.Find(message.game)) {
            SendError(id, RoomErrors::kUnknownGame, "No such game", ref);
            return;
        }
        if (!KeepsRecordsOf(message.game)) {
            SendError(id, RoomErrors::kNoRecords, "This server keeps no records of this game", ref);
            return;
        }
        if (!AllowRecordRequest(id, connection, ref, now)) {
            return;
        }
        RoomRecordRequest request;
        request.op = RoomRecordOp::Read;
        request.game = message.game;
        if (!message.ticket.empty()) {
            auto account = RedeemRecordTicket(message.ticket);
            if (!account) {
                SendError(id, account.error(), ref);
                return;
            }
            request.account = std::move(*account);
        } else {
            const RoomEntry* entry = FindRoom(connection.roomCode);
            request.account = String(entry ? entry->room->GetAccountOf(connection.player) : StringView());
            if (request.account.empty()) {
                SendError(id, RoomErrors::kNoAccount, "You have no account here: show a ticket", ref);
                return;
            }
        }
        SubmitForConnection(id, connection, std::move(request));
    }

    void RoomHub::HandleDeleteAccount(ConnectionId id, Connection& connection, const DeleteAccountMessage& message, RoomTime now) {
        const StringView ref = RoomMessageTypes::kDeleteAccount;
        if (!_records) {
            SendError(id, RoomErrors::kNoRecords, "This server keeps no records", ref);
            return;
        }
        if (!AllowRecordRequest(id, connection, ref, now)) {
            return;
        }
        auto account = RedeemRecordTicket(message.ticket);
        if (!account) {
            SendError(id, account.error(), ref);
            return;
        }
        // Before the storage is asked: a match that ends from now on must not write the record again
        for (auto& [code, entry] : _rooms) {
            entry->room->DetachAccount(*account);
            Flush(*entry, now);
        }
        RoomRecordRequest request;
        request.op = RoomRecordOp::Delete;
        request.account = std::move(*account);
        SubmitForConnection(id, connection, std::move(request));
    }

    void RoomHub::HandleJoin(ConnectionId id, Connection& connection, const JoinRoomMessage& message, RoomTime now) {
        if (!connection.roomCode.empty()) {
            SendError(id, RoomErrors::kAlreadyInRoom, "You are already in a room: leave it first", RoomMessageTypes::kJoinRoom);
            return;
        }
        RoomEntry* entry = FindRoom(message.code);
        if (!JoinBudgetOpen(connection, now)) {
            // The answer is the same whether the code exists or not, so an empty budget tells nothing about the rooms. A member who
            // comes back with the token of its seat is let in: no guess gets there (128 bits)
            const bool knownMember = message.IsReconnect() && entry && entry->room->FindByToken(message.token).has_value();
            if (!knownMember) {
                FailJoin(id, connection, ControlError{String(RoomErrors::kRateLimited), "Too many failed joins: wait a while"}, now, false);
                return;
            }
        }
        // Before the code means anything, so a refused ticket gets one answer whether the room exists or not. It guesses no code and no
        // token, so it is no failed join. A return by token carries none: the member keeps its account
        const auto claims = CheckTicket(message.ticket);
        if (!claims) {
            SendError(id, claims.error(), RoomMessageTypes::kJoinRoom);
            return;
        }
        if (!entry) {
            FailJoin(id, connection, ControlError{String(RoomErrors::kUnknownRoom), "No room has this code"}, now);
            return;
        }
        Room& room = *entry->room;

        if (message.IsReconnect()) {
            const Optional<PlayerId> player = room.FindByToken(message.token);
            if (!player) {
                FailJoin(id, connection, ControlError{String(RoomErrors::kBadToken), "The token is not a member's of this room"}, now);
                return;
            }
            // A second connection with the token of a live one replaces it
            for (const ConnectionId other : entry->connections) {
                const auto otherFound = _connections.find(other);
                if (otherFound != _connections.end() && otherFound->second.player == *player) {
                    _sendScratch.clear();
                    AppendLeftMessage(_sendScratch, RoomCloseReasons::kReplaced);
                    SendText(other, _sendScratch);
                    Detach(other, otherFound->second);
                    CloseConnection(other, RoomCloseReasons::kReplaced, now);
                    break;
                }
            }
            if (auto returned = room.MarkReturned(*player, message.token); !returned) {
                FailJoin(id, connection, returned.error(), now);
                return;
            }
            connection.roomCode = room.GetCode();
            connection.player = *player;
            connection.failedJoinsInRow = 0;
            entry->connections.push_back(id);
            entry->lastActivity = now;
            _sendScratch.clear();
            AppendJoinedMessage(_sendScratch, room.GetCode(), *player, message.token, *room.GetSeatOf(*player), room.IsHost(*player), room.HasAccount(*player));
            SendText(id, _sendScratch);
            Flush(*entry, now);
            return;
        }

        auto joined = AdmitMember(room, message.name, *claims);
        if (!joined) {
            // The code was right, so this is not a guess
            SendError(id, joined.error(), RoomMessageTypes::kJoinRoom);
            return;
        }
        connection.roomCode = room.GetCode();
        connection.player = joined->player;
        connection.failedJoinsInRow = 0;
        entry->connections.push_back(id);
        entry->lastActivity = now;
        _sendScratch.clear();
        AppendJoinedMessage(_sendScratch, room.GetCode(), joined->player, joined->token, joined->seat, room.IsHost(joined->player), room.HasAccount(joined->player));
        SendText(id, _sendScratch);
        Flush(*entry, now);
        ReadNumber(room, *claims);
    }

    void RoomHub::HandleChooseSeat(ConnectionId id, Connection& connection, const ChooseSeatMessage& message, RoomTime now) {
        RoomEntry* entry = FindRoom(connection.roomCode);
        if (!entry) {
            SendError(id, RoomErrors::kNotInRoom, "You are not in a room", RoomMessageTypes::kChooseSeat);
            return;
        }
        if (auto chosen = entry->room->ChooseSeat(connection.player, message.seat); !chosen) {
            SendError(id, chosen.error(), RoomMessageTypes::kChooseSeat);
            return;
        }
        Flush(*entry, now);
    }

    JsonView RoomHub::TapeDocument(StringView text) {
        constexpr StringView kEmptyObject = "{}";
        if (!_tape.Parse(text.empty() ? kEmptyObject : text)) {
            return {};
        }
        return JsonView(_tape, 0);
    }

    void RoomHub::HandleStart(ConnectionId id, Connection& connection, RoomTime now) {
        RoomEntry* entry = FindRoom(connection.roomCode);
        if (!entry) {
            SendError(id, RoomErrors::kNotInRoom, "You are not in a room", RoomMessageTypes::kStart);
            return;
        }
        if (auto started = entry->room->Start(connection.player, now, TapeDocument(entry->options)); !started) {
            SendError(id, started.error(), RoomMessageTypes::kStart);
            return;
        }
        Flush(*entry, now);
    }

    void RoomHub::HandleAction(ConnectionId id, Connection& connection, const ActionMessage& message, RoomTime now) {
        RoomEntry* entry = FindRoom(connection.roomCode);
        if (!entry) {
            SendError(id, RoomErrors::kNotInRoom, "You are not in a room", RoomMessageTypes::kAction);
            return;
        }
        // The outcome is public information, but the clients learn the result from the next `view`, so it is not sent
        if (auto performed = entry->room->PerformAction(connection.player, now, message.version, TapeDocument(message.action)); !performed) {
            SendError(id, performed.error(), RoomMessageTypes::kAction);
            if (performed.error().code == RoomErrors::kStaleAction) {
                ResendView(id, connection, *entry, now);
            }
            return;
        }
        Flush(*entry, now);
    }

    void RoomHub::HandleLeave(ConnectionId id, Connection& connection, RoomTime now) {
        RoomEntry* entry = FindRoom(connection.roomCode);
        if (!entry) {
            SendError(id, RoomErrors::kNotInRoom, "You are not in a room", RoomMessageTypes::kLeave);
            return;
        }
        const String code = connection.roomCode;
        entry->room->Leave(connection.player);
        _sendScratch.clear();
        AppendLeftMessage(_sendScratch, RoomCloseReasons::kLeft);
        SendText(id, _sendScratch);
        Detach(id, connection);
        connection.lastActivity = now;
        if (!CloseIfDone(code, now)) {
            Flush(*entry, now);
        }
    }

    void RoomHub::ResendView(ConnectionId id, Connection& connection, RoomEntry& entry, RoomTime now) {
        Room& room = *entry.room;
        const auto view = room.GetSeatView(connection.player);
        const auto actions = room.GetSeatActions(connection.player);
        const Optional<int> seat = room.GetSeatOf(connection.player);
        if (!view || !actions || !seat) {
            return;
        }
        // Marked before the answers are looked at: a game that breaks its contract is logged once per game version, not on every tick
        connection.sentView = true;
        connection.sentGameVersion = room.GetGameVersion();
        connection.sentSeat = *seat;
        if (!*view || !*actions) {
            LOG_ERROR("RoomHub: the game answered no view or no actions for seat {}", *seat);
            return;
        }
        _sendScratch.clear();
        AppendViewMessage(_sendScratch, room.GetCode(), *seat, room.GetGameVersion(), room.GetPhase() == RoomPhase::Finished, **view, **actions, room.GetTurnTimeLeft(connection.player, now));
        SendText(id, _sendScratch);
    }

    void RoomHub::Flush(RoomEntry& entry, RoomTime now) {
        Room& room = *entry.room;
        if (room.GetPhase() == RoomPhase::Finished && !entry.finished) {
            entry.finished = true;
            entry.finishedAt = now;
            SettleMatch(entry);
        }
        const uint64_t revision = room.GetLobbyRevision();
        const bool started = room.GetPhase() != RoomPhase::Lobby;
        // Two passes, so the connections behind on the lobby get one text in one sink call. Per connection the order is still lobby,
        // then view: pass 1 finishes before pass 2 starts, and a connection gets its `view` only in pass 2. Written once, and only
        // when a connection is behind: a room in which nothing changed costs no snapshot on every tick.
        _lobbyText.clear();
        _broadcastIds.clear();
        // Copy: a sink is not allowed to call back, but the loop must not depend on that
        _flushIds = entry.connections;
        for (const ConnectionId id : _flushIds) {
            const auto found = _connections.find(id);
            if (found == _connections.end() || found->second.sentLobbyRevision == revision) {
                continue;
            }
            found->second.sentLobbyRevision = revision;
            _broadcastIds.push_back(id);
        }
        if (!_broadcastIds.empty()) {
            AppendLobbyMessage(_lobbyText, room.GetLobbySnapshot());
            SendTextToMany(_broadcastIds, _lobbyText);
        }
        if (!started) {
            return;
        }
        for (const ConnectionId id : _flushIds) {
            const auto found = _connections.find(id);
            if (found == _connections.end()) {
                continue;
            }
            Connection& connection = found->second;
            const Optional<int> seat = room.GetSeatOf(connection.player);
            if (seat && (!connection.sentView || connection.sentGameVersion != room.GetGameVersion() || connection.sentSeat != *seat)) {
                ResendView(id, connection, entry, now);
            }
        }
    }

    void RoomHub::CloseRoom(const String& code, StringView reason, RoomTime now) {
        const auto found = _rooms.find(code);
        if (found == _rooms.end()) {
            return;
        }
        const Vector<ConnectionId> ids = found->second->connections;
        _broadcastIds.clear();
        for (const ConnectionId id : ids) {
            if (_connections.find(id) != _connections.end()) {
                _broadcastIds.push_back(id);
            }
        }
        // The same text for every member; no other send runs in between, so the scratch stays intact
        _sendScratch.clear();
        AppendLeftMessage(_sendScratch, reason);
        SendTextToMany(_broadcastIds, _sendScratch);
        for (const ConnectionId id : _broadcastIds) {
            const auto connection = _connections.find(id);
            connection->second.roomCode.clear();
            connection->second.player = 0;
            connection->second.sentLobbyRevision = 0;
            connection->second.sentView = false;
            connection->second.sentGameVersion = 0;
            connection->second.sentSeat = -1;
            connection->second.lastActivity = now;
        }
        // A match that was broken off, or one that ended in the step that closes the room
        SettleMatch(*found->second);
        _rooms.erase(found);
    }

    bool RoomHub::CloseIfDone(const String& code, RoomTime now) {
        RoomEntry* entry = FindRoom(code);
        if (!entry || !entry->room->ShouldClose(now)) {
            return false;
        }
        CloseRoom(code, RoomCloseReasons::kRoomClosed, now);
        return true;
    }

    void RoomHub::Tick(RoomTime now) {
        _tickIdle.clear();
        for (const auto& [id, connection] : _connections) {
            if (connection.roomCode.empty() && now - connection.lastActivity >= _settings.idleTimeout) {
                _tickIdle.push_back(id);
            }
        }
        for (const ConnectionId id : _tickIdle) {
            CloseConnection(id, RoomCloseReasons::kIdle, now);
        }

        // An address with no connection and a full budget is forgotten, so the map cannot grow with the clients that came and went.
        // With addressJoinRefill == 0 a spent bucket never fills again: the address stays, which is the ban that setting asks for
        for (auto it = _addresses.begin(); it != _addresses.end();) {
            if (it->second.connections == 0 && it->second.joinBudget.PeekTokens(now) >= static_cast<double>(std::max(_settings.addressJoinBurst, 1))) {
                it = _addresses.erase(it);
            } else {
                ++it;
            }
        }

        _tickCodes.clear();
        for (const auto& [code, entry] : _rooms) {
            _tickCodes.push_back(code);
        }
        for (const String& code : _tickCodes) {
            RoomEntry* entry = FindRoom(code);
            if (!entry) {
                continue;
            }
            if (_settings.lobbyTimeout.count() > 0 && entry->room->GetPhase() == RoomPhase::Lobby && now - entry->lastActivity >= _settings.lobbyTimeout) {
                CloseRoom(code, RoomCloseReasons::kLobbyTimeout, now);
                continue;
            }
            entry->room->StepComputers(now);
            if (CloseIfDone(code, now)) {
                continue;
            }
            Flush(*entry, now);
            if (entry->finished && now - entry->finishedAt >= _settings.timings.abandonedTimeout) {
                CloseRoom(code, RoomCloseReasons::kRoomFinished, now);
            }
        }
    }

}  // namespace BECore
