#include "RoomClient.h"

#include <BECore/Control/JsonViewOps.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <Rooms/RoomCode.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomLimits.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxRetiredTransports = 8;

        [[nodiscard]] std::unexpected<ControlError> Fail(StringView code, String message) {
            return std::unexpected(MakeControlError(code, std::move(message)));
        }

        /// A ticket that the server would refuse as a malformed message is not sent. The error quotes none of it
        [[nodiscard]] std::expected<void, ControlError> CheckTicketLength(StringView ticket) {
            if (ticket.size() > RoomLimits::kMaxTicketBytes) {
                return Fail(ControlErrors::kInvalidParams, Format("'ticket' must be at most {} bytes", RoomLimits::kMaxTicketBytes));
            }
            return {};
        }

        /// The message that takes a seat back: `join_room` with the token and no name
        [[nodiscard]] String MakeResumeMessage(const String& room, const String& token) {
            JoinRoomMessage message;
            message.code = room;
            message.token = token;
            return SerializeClientMessage(message);
        }

        /// @p text as compact text when it is one JSON object; `invalid_params` otherwise (the argument is the caller's, so it is refused here, not on the server)
        [[nodiscard]] std::expected<String, ControlError> CompactObject(JsonTape& tape, StringView text, StringView argument) {
            if (!tape.Parse(text) || !JsonView(tape, 0).IsObject()) {
                return Fail(ControlErrors::kInvalidParams, Format("'{}' must be the text of a JSON object", argument));
            }
            String compact;
            JsonWriter writer(compact);
            WriteJson(writer, JsonView(tape, 0));
            return compact;
        }

        /// The demand of the main loop; nullptr in a program without the core services (BagiRoomClientProbe), whose loop polls by itself
        [[nodiscard]] FrameDemand* FindFrameDemand() {
            return CoreManager::IsInstanceCreated() ? &CoreManager::GetFrameDemand() : nullptr;
        }

        /// A command left something that only the next Poll() and drain do: a clock to arm, an event to hand over
        void RequestNextPoll() {
            if (FrameDemand* demand = FindFrameDemand()) {
                demand->Request();
            }
        }

        [[nodiscard]] bool IsHumanSeat(const LobbySnapshot& lobby, int seat) {
            return std::ranges::any_of(lobby.seats, [seat](const LobbySeat& entry) { return entry.seat == seat && entry.kind == SeatKind::Human; });
        }

        /// Where this player moved between two lobbies, its seat having been @p seat. No lobby names the receiver's seat, but each carries one
        /// change: when that seat is vacated, the one that turned human is the player's
        [[nodiscard]] Optional<int> FindMovedSeat(const LobbySnapshot& before, const LobbySnapshot& after, int seat) {
            if (after.phase != RoomPhase::Lobby || !IsHumanSeat(before, seat) || IsHumanSeat(after, seat)) {
                return std::nullopt;
            }
            for (const LobbySeat& entry : after.seats) {
                if (entry.kind == SeatKind::Human && !IsHumanSeat(before, entry.seat)) {
                    return entry.seat;
                }
            }
            return std::nullopt;
        }

    }  // namespace

    RoomClient::RoomClient(RoomClientSettings settings) : _settings(std::move(settings)) {}

    RoomClient::~RoomClient() = default;

    std::expected<void, ControlError> RoomClient::Host(StringView url, StringView game, StringView name, StringView optionsJson, bool isPublic, Optional<std::chrono::milliseconds> turnLimit,
                                                       StringView ticket) {
        if (auto fits = CheckTicketLength(ticket); !fits) {
            return fits;
        }
        if (turnLimit && (*turnLimit < std::chrono::milliseconds::zero() || *turnLimit > RoomLimits::kMaxTurnLimit)) {
            return Fail(ControlErrors::kInvalidParams, Format("'turnLimit' must be from 0 to {} ms", std::chrono::milliseconds(RoomLimits::kMaxTurnLimit).count()));
        }
        auto options = CompactObject(_tape, optionsJson, "options");
        if (!options) {
            return std::unexpected(options.error());
        }
        CreateRoomMessage message;
        message.game = String(game);
        message.name = String(name);
        message.options = std::move(*options);
        message.isPublic = isPublic;
        message.turnLimit = turnLimit;
        message.ticket = String(ticket);
        return BeginRequest(url, SerializeClientMessage(message));
    }

    std::expected<void, ControlError> RoomClient::ListRooms(StringView url, StringView game) {
        ListRoomsMessage message;
        message.game = String(game);
        return BeginRequest(url, SerializeClientMessage(message), false);
    }

    std::expected<void, ControlError> RoomClient::RequestRecord(StringView url, StringView game, StringView ticket) {
        GetRecordMessage message;
        message.game = String(game);
        message.ticket = String(ticket);
        return SendRecordRequest(url, message, ticket, true);
    }

    std::expected<void, ControlError> RoomClient::DeleteAccount(StringView url, StringView ticket) {
        DeleteAccountMessage message;
        message.ticket = String(ticket);
        return SendRecordRequest(url, message, ticket, false);
    }

    std::expected<void, ControlError> RoomClient::SendRecordRequest(StringView url, const ClientMessage& message, StringView ticket, bool seatSuffices) {
        if (auto fits = CheckTicketLength(ticket); !fits) {
            return fits;
        }
        const bool outsideRoom = _state == RoomClientState::Disconnected || _state == RoomClientState::Connected;
        if (ticket.empty() && (outsideRoom || !seatSuffices)) {
            return Fail(ControlErrors::kInvalidParams, "'ticket' is needed: only a record asked for in a room goes without one");
        }
        // A text of its own and not _sendScratch: it may hold a ticket, which no member keeps once it is sent
        String text = SerializeClientMessage(message);
        if (_state == RoomClientState::InRoom && url == _url) {
            if (!_transport->SendText(text)) {
                return Fail(RoomClientErrors::kWrongState, "the connection is closing");
            }
            return {};
        }
        return BeginRequest(url, std::move(text), false);
    }

    std::expected<void, ControlError> RoomClient::Join(StringView url, StringView code, StringView name, StringView ticket) {
        if (auto fits = CheckTicketLength(ticket); !fits) {
            return fits;
        }
        const auto normalized = NormalizeRoomCode(code);
        if (!normalized) {
            // A code that cannot exist: the server would count it as a failed guess, so it is not sent
            return Fail(RoomErrors::kUnknownRoom, "no room has this code");
        }
        JoinRoomMessage message;
        message.code = *normalized;
        message.name = String(name);
        message.ticket = String(ticket);
        return BeginRequest(url, SerializeClientMessage(message));
    }

    std::expected<void, ControlError> RoomClient::BeginRequest(StringView url, String firstMessage, bool awaitsJoin) {
        if (_state == RoomClientState::Connected && !_awaitingJoin && url == _url) {
            _awaitingJoin = awaitsJoin;
            if (!_transport->SendText(firstMessage)) {
                _awaitingJoin = false;
                return Fail(RoomClientErrors::kWrongState, "the connection is closing");
            }
            return {};
        }
        if (_state != RoomClientState::Disconnected) {
            return Fail(RoomClientErrors::kWrongState, "the client is connected: leave the room or disconnect first");
        }
        if (auto started = StartConnection(url, std::move(firstMessage), awaitsJoin); !started) {
            return started;
        }
        _endReason.clear();
        _state = RoomClientState::Connecting;
        RequestNextPoll();
        return {};
    }

    std::expected<void, ControlError> RoomClient::StartConnection(StringView url, String firstMessage, bool awaitsJoin) {
        UniquePtr<IRoomTransport> transport = _settings.transportFactory ? _settings.transportFactory() : MakeDefaultRoomTransport();
        if (!transport) {
            return Fail(RoomClientErrors::kTransportUnavailable, "there is no way to connect to a room server in this build");
        }
        if (auto opened = transport->Open(url); !opened) {
            _lastError = MakeControlError(RoomClientErrors::kConnectFailed, opened.error());
            return std::unexpected(_lastError);
        }
        _transport = std::move(transport);
        _url = String(url);
        _firstMessage = std::move(firstMessage);
        _firstMessageAwaitsJoin = awaitsJoin;
        _transportOpened = false;
        _connectStart.reset();
        return {};
    }

    std::expected<void, ControlError> RoomClient::Resume(const RoomSession& session) {
        const auto code = NormalizeRoomCode(session.room);
        if (!code || !IsWellFormedToken(session.token) || session.url.empty()) {
            return Fail(RoomClientErrors::kInvalidSession, "the session is not a room and a token on an address");
        }
        if (_state != RoomClientState::Disconnected) {
            return Fail(RoomClientErrors::kWrongState, "the client is connected: leave the room or disconnect first");
        }
        if (auto started = StartConnection(session.url, MakeResumeMessage(*code, session.token)); !started) {
            return started;
        }
        _endReason.clear();
        _session = session;
        _session.room = *code;
        _room = *code;
        ClearReconnect();
        _state = RoomClientState::Reconnecting;
        RequestNextPoll();
        return {};
    }

    std::expected<void, ControlError> RoomClient::RequireRoom() const {
        if (_state != RoomClientState::InRoom) {
            return Fail(RoomClientErrors::kWrongState, "not in a room");
        }
        return {};
    }

    std::expected<void, ControlError> RoomClient::SendToServer(const ClientMessage& message) {
        BE_PROFILE_SCOPE("Client send");
        _sendScratch.clear();
        AppendClientMessage(_sendScratch, message);
        if (!_transport->SendText(_sendScratch)) {
            return Fail(RoomClientErrors::kWrongState, "the connection is closing");
        }
        return {};
    }

    std::expected<void, ControlError> RoomClient::ChooseSeat(int seat) {
        if (auto inRoom = RequireRoom(); !inRoom) {
            return inRoom;
        }
        if (auto sent = SendToServer(ChooseSeatMessage{seat}); !sent) {
            return sent;
        }
        _askedSeats.push_back(seat);
        DropSettledRequests();
        return {};
    }

    void RoomClient::DropSettledRequests() {
        // The server answers a request for the seat the player has with nothing, so no answer would remove it
        while (!_askedSeats.empty() && _askedSeats.front() == _confirmedSeat) {
            _askedSeats.erase(_askedSeats.begin());
        }
    }

    void RoomClient::UpdateHost() {
        _host = _lobby.hostSeat >= 0 && _lobby.hostSeat == _confirmedSeat;
    }

    std::expected<void, ControlError> RoomClient::Start() {
        if (auto inRoom = RequireRoom(); !inRoom) {
            return inRoom;
        }
        return SendToServer(StartMessage{});
    }

    std::expected<void, ControlError> RoomClient::SendAction(StringView actionJson) {
        if (auto inRoom = RequireRoom(); !inRoom) {
            return inRoom;
        }
        if (!_hasView) {
            return Fail(RoomClientErrors::kWrongState, "no view yet: the game has not started");
        }
        auto action = CompactObject(_tape, actionJson, "action");
        if (!action) {
            return std::unexpected(action.error());
        }
        ActionMessage message;
        message.version = _viewVersion;
        message.action = std::move(*action);
        return SendToServer(message);
    }

    std::expected<void, ControlError> RoomClient::Leave() {
        if (_state == RoomClientState::Reconnecting) {
            // There is no connection to ask on; the player is leaving, so the seat is not asked for again
            _session = {};
            Disconnect();
            return {};
        }
        if (auto inRoom = RequireRoom(); !inRoom) {
            return inRoom;
        }
        if (auto sent = SendToServer(LeaveMessage{}); !sent) {
            return sent;
        }
        _session = {};
        return {};
    }

    void RoomClient::Disconnect() {
        const bool active = _transport || _state == RoomClientState::Reconnecting;
        if (_transport) {
            Retire();
        }
        if (active) {
            Emit(RoomClientEventKind::Closed, {}, "disconnected", {}, kRoomTransportNormalClosure);
            RequestNextPoll();
        }
        ResetConnection();
        ClearReconnect();
        ForgetRoom();
        _endReason.clear();
        _state = RoomClientState::Disconnected;
    }

    void RoomClient::Retire() {
        _transport->Close(kRoomTransportNormalClosure, "disconnect");
        _retired.push_back(std::move(_transport));
        _transport.reset();
    }

    void RoomClient::RetireAborted() {
        _transport->Abort();
        _retired.push_back(std::move(_transport));
        _transport.reset();
    }

    void RoomClient::Poll() {
        Poll(std::chrono::steady_clock::now());
    }

    void RoomClient::Poll(RoomTime now) {
        BE_PROFILE_SCOPE("Client poll");
        _now = now;
        for (size_t i = 0; i < _retired.size();) {
            bool closed = false;
            while (!closed && _retired[i]->PollEvent(_polled)) {
                closed = _polled.kind == RoomTransportEventKind::Closed;
            }
            if (closed) {
                _retired.erase(_retired.begin() + static_cast<ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
        if (_state == RoomClientState::Reconnecting) {
            if (!_lostAt) {
                // A Resume(): the loss is now
                _lostAt = _now;
            }
            if (!_transport && _retryAt && _now >= *_retryAt) {
                StartAttempt();
            }
        }
        while (_transport && _transport->PollEvent(_polled)) {
            HandleTransportEvent(_polled);
        }
        CheckTimers();
        WakeAtNextTimer();
    }

    void RoomClient::DrainEvents(Vector<RoomClientEvent>& out) {
        if (_events.empty()) {
            return;
        }
        out.insert(out.end(), eastl::make_move_iterator(_events.begin()), eastl::make_move_iterator(_events.end()));
        _events.clear();
    }

    void RoomClient::HandleTransportEvent(const RoomTransportEvent& event) {
        switch (event.kind) {
            case RoomTransportEventKind::Opened:
                _transportOpened = true;
                _connectStart.reset();
                _lastReceived = _now;
                _pingOutstanding = false;
                if (_state == RoomClientState::Connecting) {
                    _state = RoomClientState::Connected;
                    Emit(RoomClientEventKind::Connected);
                }
                if (!_firstMessage.empty()) {
                    _awaitingJoin = _firstMessageAwaitsJoin;
                    if (!_transport->SendText(_firstMessage)) {
                        // The connection ended already: its Closed is next
                        _awaitingJoin = false;
                    }
                    _firstMessage.clear();
                }
                break;
            case RoomTransportEventKind::Text:
                HandleText(event.text);
                break;
            case RoomTransportEventKind::Closed:
                OnTransportClosed(event);
                break;
        }
    }

    void RoomClient::HandleText(StringView text) {
        // Any text is life, one that does not parse too
        _lastReceived = _now;
        _pingOutstanding = false;
        auto parsed = ParseServerMessage(_tape, text, RoomLimits::kMaxServerMessageBytes);
        if (!parsed) {
            LOG_WARNING("Room client: a message from the server was dropped: {}", parsed.error().message);
            _lastError = MakeControlError(RoomClientErrors::kBadServerMessage, parsed.error().message);
            Emit(RoomClientEventKind::Error, _lastError.code, _lastError.message);
            return;
        }
        std::visit(Overload{
                       [&](JoinedMessage& message) { OnJoined(std::move(message)); },
                       [&](LobbyMessage& message) { OnLobby(std::move(message)); },
                       [&](ViewMessage& message) { OnView(std::move(message)); },
                       [&](ErrorMessage& message) { OnError(std::move(message)); },
                       [&](LeftMessage& message) { OnLeft(std::move(message)); },
                       [](const PongMessage&) {},
                       [&](RoomListMessage& message) { OnRoomList(std::move(message)); },
                       // A newer server may send messages this client does not know
                       [](const UnknownServerMessage&) {},
                       [&](RecordMessage& message) { OnRecord(std::move(message)); },
                       [&](const AccountDeletedMessage&) { OnAccountDeleted(); },
                   },
                   *parsed);
    }

    void RoomClient::OnJoined(JoinedMessage&& message) {
        const bool resumed = _state == RoomClientState::Reconnecting;
        ForgetRoom();
        _awaitingJoin = false;
        _state = RoomClientState::InRoom;
        _room = std::move(message.room);
        _player = message.player;
        _confirmedSeat = message.seat;
        _host = message.host;
        _account = message.account;
        _session.url = _url;
        _session.room = _room;
        _session.token = std::move(message.token);
        if (resumed) {
            ClearReconnect();
            Emit(RoomClientEventKind::Resumed);
        } else {
            Emit(RoomClientEventKind::Joined);
        }
    }

    void RoomClient::OnLobby(LobbyMessage&& message) {
        if (_state != RoomClientState::InRoom || message.room != _room) {
            LOG_WARNING("Room client: a lobby message outside the room was dropped");
            return;
        }
        if (const Optional<int> moved = FindMovedSeat(_lobby, message, _confirmedSeat)) {
            _confirmedSeat = *moved;
            // The move answers the first request for that seat; those before it have had their answers
            if (auto answered = std::ranges::find(_askedSeats, *moved); answered != _askedSeats.end()) {
                _askedSeats.erase(_askedSeats.begin(), answered + 1);
            }
            DropSettledRequests();
        }
        _lobby = std::move(message);
        UpdateHost();
        Emit(RoomClientEventKind::LobbyChanged);
    }

    void RoomClient::OnView(ViewMessage&& message) {
        if (_state != RoomClientState::InRoom || message.room != _room) {
            LOG_WARNING("Room client: a view message outside the room was dropped");
            return;
        }
        _hasView = true;
        _confirmedSeat = message.seat;
        _askedSeats.clear();
        _viewVersion = message.version;
        _finished = message.finished;
        _turnDeadline = message.timeLeft ? Optional<RoomTime>(_now + *message.timeLeft) : std::nullopt;
        _view = std::move(message.view);
        _actions = std::move(message.actions);
        UpdateHost();
        Emit(RoomClientEventKind::ViewChanged);
    }

    void RoomClient::OnError(ErrorMessage&& message) {
        if (_state == RoomClientState::Reconnecting && _awaitingJoin) {
            // The server refused to take the token back. Whatever the reason, asking again would not change it
            _lastError = MakeControlError(message.code, message.message);
            const bool gone = message.code == RoomErrors::kBadToken || message.code == RoomErrors::kUnknownRoom;
            GiveUp(gone ? RoomClientCloseReasons::kRoomGone : StringView(message.code), message.message, gone);
            return;
        }
        // A refusal that names another request is no answer to a join sent behind it: a list, a record, or a command of the room just left,
        // whose refusal comes after its `left`. One that names none may be the join's
        if (message.ref.empty() || message.ref == RoomMessageTypes::kCreateRoom || message.ref == RoomMessageTypes::kJoinRoom) {
            _awaitingJoin = false;
        }
        if (message.ref == RoomMessageTypes::kChooseSeat) {
            // The server answers in order, so this refuses the oldest request
            if (!_askedSeats.empty()) {
                _askedSeats.erase(_askedSeats.begin());
                DropSettledRequests();
            }
        } else if (message.ref.empty() && message.code == RoomErrors::kRateLimited) {
            // The refused message is not named, so no request can be counted as pending. A granted one still moves the player by its lobby
            _askedSeats.clear();
        }
        _lastError = MakeControlError(message.code, message.message);
        Emit(RoomClientEventKind::Error, message.code, message.message, message.ref);
    }

    void RoomClient::OnRoomList(RoomListMessage&& message) {
        if (_state != RoomClientState::Connected) {
            LOG_WARNING("Room client: a rooms message outside a connection without a room was dropped");
            return;
        }
        _roomList = std::move(message);
        Emit(RoomClientEventKind::RoomList);
    }

    void RoomClient::OnRecord(RecordMessage&& message) {
        _record = std::move(message);
        Emit(RoomClientEventKind::RecordChanged);
    }

    void RoomClient::OnAccountDeleted() {
        _record = {};
        _account = false;
        Emit(RoomClientEventKind::AccountDeleted);
    }

    void RoomClient::OnLeft(LeftMessage&& message) {
        ForgetRoom();
        _session = {};
        _awaitingJoin = false;
        if (_state == RoomClientState::InRoom) {
            _state = RoomClientState::Connected;
        }
        if (StringView(message.reason) == RoomClientCloseReasons::kReplaced) {
            // The server closes this connection next; another device has the seat and this one does not take it back
            _endReason = message.reason;
        }
        Emit(RoomClientEventKind::Left, message.reason);
    }

    void RoomClient::OnTransportClosed(const RoomTransportEvent& event) {
        _transport.reset();
        OnConnectionEnded(event.closeCode, event.reason);
    }

    void RoomClient::ResetConnection() {
        _firstMessage.clear();
        _awaitingJoin = false;
        _transportOpened = false;
        _connectStart.reset();
        _pingOutstanding = false;
        _askedSeats.clear();
        _record = {};
    }

    void RoomClient::ClearReconnect() {
        _lostAt.reset();
        _retryAt.reset();
        _failedAttempts = 0;
    }

    void RoomClient::OnConnectionEnded(uint16_t closeCode, StringView reason, StringView endCode) {
        const RoomClientState before = _state;
        ResetConnection();
        if (before != RoomClientState::InRoom && before != RoomClientState::Reconnecting) {
            ForgetRoom();
            _state = RoomClientState::Disconnected;
            Emit(RoomClientEventKind::Closed, endCode.empty() ? StringView(_endReason) : endCode, reason, {}, closeCode);
            _endReason.clear();
            return;
        }

        // The server closes with 1008 a client that broke its limits: retrying would be the same abuse
        const bool policy = closeCode == kRoomTransportPolicyViolation;
        const bool retry = _settings.reconnect && _session.IsValid() && !policy;
        if (before == RoomClientState::InRoom) {
            _lostAt = _now;
            _failedAttempts = 0;
            Emit(RoomClientEventKind::ConnectionLost, {}, reason, {}, closeCode, retry);
        }
        if (!retry) {
            ForgetRoom();
            ClearReconnect();
            _state = RoomClientState::Disconnected;
            const StringView code = !policy ? StringView() : (reason.empty() ? RoomClientCloseReasons::kRateLimited : reason);
            Emit(RoomClientEventKind::Closed, code, reason, {}, closeCode);
            return;
        }
        _state = RoomClientState::Reconnecting;
        ScheduleRetry();
    }

    std::chrono::milliseconds RoomClient::GetBackoff() const {
        std::chrono::milliseconds wait = _settings.backoffStart;
        for (int i = 0; i < _failedAttempts && wait < _settings.backoffMax; ++i) {
            wait *= 2;
        }
        return std::min(wait, _settings.backoffMax);
    }

    void RoomClient::ScheduleRetry() {
        _retryAt = _now + GetBackoff();
        ++_failedAttempts;
    }

    void RoomClient::StartAttempt() {
        if (_retired.size() >= kMaxRetiredTransports) {
            ScheduleRetry();  // the earlier attempts have not ended yet (a name lookup that hangs): no more threads on top of them
            return;
        }
        _retryAt.reset();
        if (auto started = StartConnection(_url, MakeResumeMessage(_session.room, _session.token)); !started) {
            // An address or a platform that cannot connect does not get better by waiting
            GiveUp(started.error().code, started.error().message, false);
            return;
        }
        _connectStart = _now;
    }

    void RoomClient::GiveUp(StringView code, StringView message, bool forgetSession, uint16_t closeCode) {
        if (_transport) {
            Retire();
        }
        ResetConnection();
        ClearReconnect();
        ForgetRoom();
        if (forgetSession) {
            _session = {};
        }
        _endReason.clear();
        _state = RoomClientState::Disconnected;
        Emit(RoomClientEventKind::Closed, code, message, {}, closeCode);
    }

    void RoomClient::CheckTimers() {
        if (_state == RoomClientState::Reconnecting && _lostAt && _now - *_lostAt >= _settings.reconnectGiveUp) {
            GiveUp(RoomClientCloseReasons::kGaveUp, "the connection did not come back in time", true);
            return;
        }
        if (!_transport) {
            return;
        }
        if (!_transportOpened) {
            if (!_connectStart) {
                _connectStart = _now;
            } else if (_now - *_connectStart >= _settings.connectTimeout) {
                RetireAborted();
                OnConnectionEnded(kRoomTransportAbnormalClosure, "the connection did not open in time", RoomClientCloseReasons::kConnectTimeout);
            }
            return;
        }
        const auto silent = _now - _lastReceived;
        if (_settings.silenceLimit.count() > 0 && silent >= _settings.silenceLimit) {
            RetireAborted();
            OnConnectionEnded(kRoomTransportAbnormalClosure, "nothing came from the server");
            return;
        }
        if (_settings.pingInterval.count() > 0 && !_pingOutstanding && silent >= _settings.pingInterval) {
            // One at a time: the next waits for something to arrive. A send that fails means the connection is closing, which is reported
            _pingOutstanding = true;
            _sendScratch.clear();
            AppendClientMessage(_sendScratch, PingMessage{});
            _transport->SendText(_sendScratch);
        }
    }

    void RoomClient::WakeAtNextTimer() const {
        FrameDemand* demand = FindFrameDemand();
        if (demand == nullptr) {
            return;
        }
        // Every moment at which Poll() acts by time alone; the demand keeps the nearest
        if (_state == RoomClientState::Reconnecting && _lostAt) {
            demand->WakeAt(*_lostAt + _settings.reconnectGiveUp);
        }
        if (_retryAt) {
            demand->WakeAt(*_retryAt);
        }
        if (!_transport) {
            return;
        }
        if (!_transportOpened) {
            if (_connectStart) {
                demand->WakeAt(*_connectStart + _settings.connectTimeout);
            }
            return;
        }
        if (_settings.silenceLimit.count() > 0) {
            demand->WakeAt(_lastReceived + _settings.silenceLimit);
        }
        if (_settings.pingInterval.count() > 0 && !_pingOutstanding) {
            demand->WakeAt(_lastReceived + _settings.pingInterval);
        }
    }

    void RoomClient::ForgetRoom() {
        _room.clear();
        _player = 0;
        _confirmedSeat = -1;
        _askedSeats.clear();
        _host = false;
        _account = false;
        _lobby = {};
        _roomList = {};
        _hasView = false;
        _view = kEmptyRoomDocument;
        _actions = "[]";
        _viewVersion = 0;
        _finished = false;
        _turnDeadline.reset();
    }

    void RoomClient::Emit(RoomClientEventKind kind, StringView code, StringView message, StringView ref, uint16_t closeCode, bool willRetry) {
        // The state is in the getters, so a change that is already announced and not yet taken is announced once
        const bool coalesces = kind == RoomClientEventKind::LobbyChanged || kind == RoomClientEventKind::ViewChanged;
        if (coalesces && !_events.empty() && _events.back().kind == kind) {
            return;
        }
        if (_events.size() >= kMaxQueuedRoomClientEvents) {
            _events.erase(_events.begin());
        }
        RoomClientEvent& event = _events.emplace_back();
        event.kind = kind;
        event.code = String(code);
        event.message = String(message);
        event.ref = String(ref);
        event.closeCode = closeCode;
        event.willRetry = willRetry;
    }

}  // namespace BECore
