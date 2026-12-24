#include "Room.h"

#include <Rooms/RoomCode.h>
#include <Rooms/RoomErrors.h>

namespace BECore {

    namespace {

        ControlError MakeError(StringView code, StringView message) {
            return ControlError{String(code), String(message)};
        }

        /// How many tokens AddMember draws before it gives up (a collision of 128 bits never happens, a constant RandomFn does)
        constexpr int kMaxTokenAttempts = 16;

    }  // namespace

    Room::Room(String code, SeatedGameInfo info, RandomFn random, SeatedGameFactory factory, RoomTimings timings)
        : _code(std::move(code)), _info(std::move(info)), _random(std::move(random)), _factory(std::move(factory)), _timings(timings) {
        // The upper bound keeps `now + turnLimit` inside the clock's range
        _timings.turnLimit = std::clamp(_timings.turnLimit, std::chrono::milliseconds::zero(), std::chrono::milliseconds(RoomLimits::kMaxTurnLimit));
    }

    const Room::Member* Room::FindMember(PlayerId player) const {
        for (const Member& member : _members) {
            if (member.id == player) {
                return &member;
            }
        }
        return nullptr;
    }

    Room::Member* Room::FindMember(PlayerId player) {
        for (Member& member : _members) {
            if (member.id == player) {
                return &member;
            }
        }
        return nullptr;
    }

    Optional<int> Room::FindLowestFreeSeat() const {
        for (int seat = 0; seat < _info.seatCount; ++seat) {
            if (!GetPlayerAt(seat)) {
                return seat;
            }
        }
        return std::nullopt;
    }

    void Room::BumpLobbyRevision() {
        ++_lobbyRevision;
    }

    std::expected<RoomMemberJoined, ControlError> Room::AddMember(StringView name, StringView account) {
        Optional<String> cleanName = SanitizePlayerName(name);
        if (!cleanName) {
            return std::unexpected(MakeError(RoomErrors::kBadName, Format("The name must be {} to {} bytes of printable text", RoomLimits::kMinNameBytes, RoomLimits::kMaxNameBytes)));
        }
        if (_phase != RoomPhase::Lobby) {
            return std::unexpected(MakeError(RoomErrors::kGameStarted, "The game has started: only a member can return, with the token"));
        }
        const Optional<int> freeSeat = FindLowestFreeSeat();
        if (!freeSeat) {
            return std::unexpected(MakeError(RoomErrors::kRoomFull, "The room is full"));
        }
        if (!account.empty() && std::any_of(_members.begin(), _members.end(), [account](const Member& member) { return StringView(member.account) == account; })) {
            return std::unexpected(MakeError(RoomErrors::kAccountInRoom, "Your account has a seat in this room already"));
        }
        const int seat = *freeSeat;

        String token = GenerateToken(_random);
        for (int attempt = 1; FindByToken(token); ++attempt) {
            if (attempt >= kMaxTokenAttempts) {
                return std::unexpected(MakeError(RoomErrors::kInternalError, "No free token could be made"));
            }
            token = GenerateToken(_random);
        }

        Member member;
        member.id = _nextPlayer++;
        member.name = std::move(*cleanName);
        member.token = token;
        member.account = String(account);
        member.seat = seat;
        const PlayerId id = member.id;
        _members.push_back(std::move(member));
        if (_host == 0) {
            _host = id;
        }
        BumpLobbyRevision();
        return RoomMemberJoined{id, std::move(token), seat};
    }

    bool Room::RemoveMember(PlayerId player) {
        if (_phase != RoomPhase::Lobby || !HasMember(player)) {
            return false;
        }
        EraseMember(player);
        return true;
    }

    void Room::EraseMember(PlayerId player) {
        for (size_t i = 0; i < _members.size(); ++i) {
            if (_members[i].id == player) {
                _members.erase(_members.begin() + static_cast<ptrdiff_t>(i));
                break;
            }
        }
        if (_host == player) {
            PassHost();
        }
        BumpLobbyRevision();
    }

    bool Room::Leave(PlayerId player) {
        if (!HasMember(player)) {
            return false;
        }
        EraseMember(player);
        return true;
    }

    void Room::PassHost() {
        _host = 0;
        int bestSeat = _info.seatCount;
        for (const Member& member : _members) {
            if (member.connected && member.seat < bestSeat) {
                bestSeat = member.seat;
                _host = member.id;
            }
        }
    }

    std::expected<void, ControlError> Room::Start(PlayerId host, RoomTime now, JsonView options) {
        if (!HasMember(host)) {
            return std::unexpected(MakeError(RoomErrors::kNotInRoom, "You are not in this room"));
        }
        if (!IsHost(host)) {
            return std::unexpected(MakeError(RoomErrors::kNotHost, "Only the host can start the game"));
        }
        if (_phase != RoomPhase::Lobby) {
            return std::unexpected(MakeError(RoomErrors::kGameStarted, "The game has already started"));
        }
        UniquePtr<ISeatedGame> game = _factory ? _factory() : nullptr;
        if (!game || game->GetSeatCount() != _info.seatCount) {
            return std::unexpected(MakeError(RoomErrors::kInternalError, "The game could not be created"));
        }
        if (!options.IsValid()) {
            _scratchText = kEmptyRoomDocument;
            if (!_scratchTape.Parse(_scratchText)) {
                return std::unexpected(MakeError(RoomErrors::kInternalError, "The game could not be created"));
            }
            options = JsonView(_scratchTape, 0);
        }
        if (auto started = game->Start(_random(), options); !started) {
            return std::unexpected(std::move(started.error()));
        }
        _game = std::move(game);
        _phase = RoomPhase::Playing;
        _lastComputerMove = now;
        TakeRoster();
        BumpLobbyRevision();
        FinishIfDone();
        UpdateTurnClocks(now, std::nullopt);
        return {};
    }

    void Room::TakeRoster() {
        if (!_keepsRecord || std::none_of(_members.begin(), _members.end(), [](const Member& member) { return !member.account.empty(); })) {
            return;
        }
        Roster roster;
        roster.seats.resize(static_cast<size_t>(_info.seatCount));
        for (const Member& member : _members) {
            roster.seats[static_cast<size_t>(member.seat)] = RosterSeat{member.id, member.account};
        }
        roster.id = GenerateToken(_random);
        _roster = std::move(roster);
    }

    String Room::ReadMatchResult() {
        _scratchText.clear();
        JsonWriter writer(_scratchText);
        if (!_game->WriteMatchResult(writer)) {
            return {};
        }
        if (!writer.IsComplete() || !_scratchTape.Parse(_scratchText) || !JsonView(_scratchTape, 0).IsObject()) {
            LOG_ERROR("Room: the game wrote no complete object as the result of its match");
            return {};
        }
        return _scratchText;
    }

    Optional<SeatedMatch> Room::TakeMatch() {
        if (!_roster) {
            return std::nullopt;
        }
        SeatedMatch match;
        match.id = std::move(_roster->id);
        match.finished = _phase == RoomPhase::Finished;
        match.result = ReadMatchResult();
        match.seats.reserve(_roster->seats.size());
        for (RosterSeat& seat : _roster->seats) {
            SeatedMatchSeat& entry = match.seats.emplace_back();
            entry.person = seat.player != 0;
            entry.account = std::move(seat.account);
            if (entry.person) {
                // After the start only Leave() takes a member out
                const Member* member = FindMember(seat.player);
                entry.end = !member ? SeatedSeatEnd::Left : member->connected ? SeatedSeatEnd::Present : SeatedSeatEnd::Away;
            }
        }
        _roster.reset();
        return match;
    }

    void Room::SetAccountNumber(StringView account, Optional<int64_t> number) {
        if (account.empty()) {
            return;
        }
        for (Member& member : _members) {
            if (StringView(member.account) == account && member.number != number) {
                member.number = number;
                BumpLobbyRevision();
            }
        }
    }

    void Room::DetachAccount(StringView account) {
        if (account.empty()) {
            return;
        }
        for (Member& member : _members) {
            if (StringView(member.account) == account) {
                member.account.clear();
                member.number.reset();
                BumpLobbyRevision();
            }
        }
        if (!_roster) {
            return;
        }
        for (RosterSeat& seat : _roster->seats) {
            if (StringView(seat.account) == account) {
                seat.account.clear();
            }
        }
    }

    void Room::FinishIfDone() {
        if (_phase == RoomPhase::Playing && _game && _game->IsFinished()) {
            _phase = RoomPhase::Finished;
            BumpLobbyRevision();
        }
    }

    void Room::UpdateTurnClocks(RoomTime now, Optional<int> mover) {
        if (_timings.turnLimit == std::chrono::milliseconds::zero()) {
            return;
        }
        for (Member& member : _members) {
            if (_phase != RoomPhase::Playing) {
                member.turnEnd.reset();
                continue;
            }
            const auto actions = _game->GetSeatActions(member.seat);
            if (actions && !*actions) {
                LOG_ERROR("Room: the game answered no actions for seat {}", member.seat);
            }
            if (!actions || !*actions || (*actions)->Count() == 0) {
                member.turnEnd.reset();
            } else if (!member.turnEnd || mover == member.seat) {
                member.turnEnd = now + _timings.turnLimit;
            }
        }
    }

    bool Room::IsTurnTimeOver(int seat, RoomTime now) const {
        return std::any_of(_members.begin(), _members.end(), [seat, now](const Member& member) { return member.seat == seat && member.turnEnd && now >= *member.turnEnd; });
    }

    Optional<std::chrono::milliseconds> Room::GetTurnTimeLeft(PlayerId player, RoomTime now) const {
        const Member* member = FindMember(player);
        if (!member || !member->turnEnd) {
            return std::nullopt;
        }
        // The upper bound holds for a caller whose time went back: a client refuses more than a limit can be
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(*member->turnEnd - now);
        return std::clamp(left, std::chrono::milliseconds::zero(), _timings.turnLimit);
    }

    uint64_t Room::GetGameVersion() const {
        return _game ? _game->GetStateVersion() : 0;
    }

    std::expected<UniquePtr<SeatedOutcome>, ControlError> Room::PerformAction(PlayerId player, RoomTime now, uint64_t version, JsonView action) {
        const Member* member = FindMember(player);
        if (!member) {
            return std::unexpected(MakeError(RoomErrors::kNotInRoom, "You are not in this room"));
        }
        if (!_game) {
            return std::unexpected(MakeError(RoomErrors::kNotStarted, "The game has not started"));
        }
        if (version != _game->GetStateVersion()) {
            return std::unexpected(MakeError(RoomErrors::kStaleAction, "The game has moved on: look at the new view"));
        }
        if (!member->connected) {
            return std::unexpected(MakeError(RoomErrors::kNotYourTurn, "The player is away"));
        }
        auto outcome = _game->PerformSeatAction(member->seat, action);
        if (outcome) {
            FinishIfDone();
            UpdateTurnClocks(now, member->seat);
        }
        return outcome;
    }

    std::expected<UniquePtr<SeatedView>, ControlError> Room::GetSeatView(PlayerId player) const {
        const Member* member = FindMember(player);
        if (!member) {
            return std::unexpected(MakeError(RoomErrors::kNotInRoom, "You are not in this room"));
        }
        if (!_game) {
            return std::unexpected(MakeError(RoomErrors::kNotStarted, "The game has not started"));
        }
        return _game->GetSeatView(member->seat);
    }

    std::expected<UniquePtr<SeatedActions>, ControlError> Room::GetSeatActions(PlayerId player) const {
        const Member* member = FindMember(player);
        if (!member) {
            return std::unexpected(MakeError(RoomErrors::kNotInRoom, "You are not in this room"));
        }
        if (!_game) {
            return std::unexpected(MakeError(RoomErrors::kNotStarted, "The game has not started"));
        }
        return _game->GetSeatActions(member->seat);
    }

    bool Room::MarkAway(PlayerId player, RoomTime now) {
        Member* member = FindMember(player);
        if (!member || _phase == RoomPhase::Lobby) {
            return false;
        }
        if (member->connected) {
            member->connected = false;
            member->awaySince = now;
            BumpLobbyRevision();
        }
        return true;
    }

    std::expected<void, ControlError> Room::MarkReturned(PlayerId player, StringView token) {
        Member* member = FindMember(player);
        if (!member) {
            return std::unexpected(MakeError(RoomErrors::kNotInRoom, "You are not in this room"));
        }
        if (FindByToken(token) != player) {
            return std::unexpected(MakeError(RoomErrors::kBadToken, "The token is not this player's"));
        }
        if (!member->connected) {
            member->connected = true;
            if (_host == 0) {
                PassHost();
            }
            BumpLobbyRevision();
        }
        return {};
    }

    bool Room::IsSeatComputerControlled(int seat, RoomTime now) const {
        if (_phase == RoomPhase::Lobby || seat < 0 || seat >= _info.seatCount) {
            return false;
        }
        const Optional<PlayerId> player = GetPlayerAt(seat);
        if (!player) {
            return true;
        }
        const Member* member = FindMember(*player);
        return !member->connected && now - member->awaySince >= _timings.reconnectGrace;
    }

    bool Room::StepComputers(RoomTime now) {
        if (_phase != RoomPhase::Playing || !_game || now - _lastComputerMove < _timings.computerDelay) {
            return false;
        }
        for (int seat = 0; seat < _info.seatCount; ++seat) {
            if (!IsSeatComputerControlled(seat, now) && !IsTurnTimeOver(seat, now)) {
                continue;
            }
            _scratchText.clear();
            JsonWriter writer(_scratchText);
            if (!_game->ChooseComputerAction(seat, writer)) {
                continue;
            }
            // The text goes through the tape like a person's action, so a game that writes nothing, two values, half an object or no
            // object is skipped instead of reaching PerformSeatAction
            if (!writer.IsComplete() || !_scratchTape.Parse(_scratchText) || !JsonView(_scratchTape, 0).IsObject()) {
                LOG_ERROR("Room: the game wrote no complete action object for the computer of seat {}", seat);
                continue;
            }
            if (auto performed = _game->PerformSeatAction(seat, JsonView(_scratchTape, 0)); !performed) {
                // No room code, name or game message in the log: the platform's log is not a place for them
                LOG_ERROR("Room: the game refused the computer's action for seat {}: {}", seat, performed.error().code);
                return false;
            }
            _lastComputerMove = now;
            FinishIfDone();
            UpdateTurnClocks(now, seat);
            return true;
        }
        return false;
    }

    bool Room::ShouldClose(RoomTime now) const {
        if (_members.empty()) {
            return true;
        }
        if (_phase == RoomPhase::Lobby) {
            return false;
        }
        for (const Member& member : _members) {
            if (member.connected || now - member.awaySince < _timings.abandonedTimeout) {
                return false;
            }
        }
        return true;
    }

    Optional<PlayerId> Room::FindByToken(StringView token) const {
        // Every member is compared over the whole length of the longer text, with no early exit, so the time says nothing about
        // how many characters are right or which member is nearly right
        Optional<PlayerId> found;
        for (const Member& member : _members) {
            const size_t length = std::max(member.token.size(), token.size());
            unsigned difference = member.token.size() != token.size() ? 1u : 0u;
            for (size_t i = 0; i < length; ++i) {
                const unsigned a = i < member.token.size() ? static_cast<unsigned char>(member.token[i]) : 0u;
                const unsigned b = i < token.size() ? static_cast<unsigned char>(token[i]) : 0u;
                difference |= a ^ b;
            }
            if (difference == 0) {
                found = member.id;
            }
        }
        return found;
    }

    std::expected<void, ControlError> Room::ChooseSeat(PlayerId player, int64_t seat) {
        Member* found = FindMember(player);
        if (!found) {
            return std::unexpected(MakeError(RoomErrors::kNotInRoom, "You are not in this room"));
        }
        if (_phase != RoomPhase::Lobby) {
            return std::unexpected(MakeError(RoomErrors::kGameStarted, "The seats cannot change once the game has started"));
        }
        if (seat < 0 || seat >= _info.seatCount) {
            return std::unexpected(MakeError(RoomErrors::kInvalidSeat, "No such seat"));
        }
        const int target = static_cast<int>(seat);
        if (found->seat == target) {
            return {};
        }
        if (GetPlayerAt(target)) {
            return std::unexpected(MakeError(RoomErrors::kSeatTaken, "The seat is taken"));
        }
        found->seat = target;
        BumpLobbyRevision();
        return {};
    }

    bool Room::IsHost(PlayerId player) const {
        return player != 0 && player == _host;
    }

    Optional<int> Room::GetSeatOf(PlayerId player) const {
        const Member* member = FindMember(player);
        if (!member) {
            return std::nullopt;
        }
        return member->seat;
    }

    Optional<PlayerId> Room::GetPlayerAt(int seat) const {
        for (const Member& member : _members) {
            if (member.seat == seat) {
                return member.id;
            }
        }
        return std::nullopt;
    }

    bool Room::HasMember(PlayerId player) const {
        return FindMember(player) != nullptr;
    }

    bool Room::HasAccount(PlayerId player) const {
        const Member* member = FindMember(player);
        return member && !member->account.empty();
    }

    void Room::SetLobbyOptions(JsonView options) {
        String kept;
        if (options.IsObject()) {
            Vector<PublicOptionRef> found;
            for (const String& name : _info.publicOptions) {
                if (found.size() >= RoomLimits::kMaxLobbyOptions) {
                    break;
                }
                const Optional<JsonView> value = options.Find(StringView(name.data(), name.size()));
                const bool listed = std::any_of(found.begin(), found.end(), [&name](const PublicOptionRef& option) { return option.key == name; });
                if (value && IsPublicOptionValue(*value) && !listed) {
                    found.push_back({name, *value});
                }
            }
            AppendPublicOptions(kept, found);
        }
        if (kept != _lobbyOptions) {
            _lobbyOptions = std::move(kept);
            BumpLobbyRevision();
        }
    }

    StringView Room::GetAccountOf(PlayerId player) const {
        const Member* member = FindMember(player);
        return member ? StringView(member->account) : StringView();
    }

    LobbySnapshot Room::GetLobbySnapshot() const {
        LobbySnapshot lobby;
        lobby.room = _code;
        lobby.game = _info.name;
        lobby.phase = _phase;
        lobby.hostSeat = -1;
        lobby.seats.reserve(static_cast<size_t>(_info.seatCount));
        for (int seat = 0; seat < _info.seatCount; ++seat) {
            LobbySeat entry;
            entry.seat = seat;
            const Optional<PlayerId> player = GetPlayerAt(seat);
            if (player) {
                const Member* member = FindMember(*player);
                entry.kind = SeatKind::Human;
                entry.name = member->name;
                entry.connected = member->connected;
                entry.account = !member->account.empty();
                entry.number = member->number;
                if (*player == _host) {
                    lobby.hostSeat = seat;
                }
            } else {
                entry.kind = _phase == RoomPhase::Lobby ? SeatKind::Empty : SeatKind::Computer;
            }
            lobby.seats.push_back(std::move(entry));
        }
        lobby.options = _lobbyOptions;
        lobby.turnLimit = _timings.turnLimit;
        return lobby;
    }

    RoomListing Room::GetListing() const {
        RoomListing listing;
        listing.room = _code;
        if (const Member* host = FindMember(_host)) {
            listing.host = host->name;
        }
        listing.taken = static_cast<int>(_members.size());
        listing.seats = _info.seatCount;
        listing.started = _phase != RoomPhase::Lobby;
        listing.options = _lobbyOptions;
        listing.turnLimit = _timings.turnLimit;
        return listing;
    }

}  // namespace BECore
