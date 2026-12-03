#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <Games/SeatedGameRegistry.h>
#include <Rooms/RoomLimits.h>
#include <Rooms/RoomProtocol.h>

namespace BECore {

    /// What AddMember gives the new member
    struct RoomMemberJoined {
        PlayerId player = 0;
        /// The reconnect secret: goes to its owner only
        String token;
        int seat = 0;
    };

    /**
     * @brief One room: who sits where, who hosts, and where the room is in its life.
     *
     * Pure logic over PlayerId: no connections (the hub maps those), no JSON of its own (the hub makes the messages from
     * GetLobbySnapshot), no clock and no randomness of its own (both are passed in). Not thread-safe: the caller serializes calls.
     *
     * Everybody who joins takes the lowest free seat at once, so every member has a seat and there are no spectators.
     * Strings that come from a client (names, tokens) are checked here again: the room does not rely on the parser.
     *
     * The room is in the lobby until the host calls Start(); then it owns the game (made by the factory) and plays it.
     * A seat nobody holds (an empty one, one whose player left, one whose player has been away
     * longer than the grace) is played by a computer through StepComputers().
     *
     * With RoomTimings::turnLimit set, a member's seat that has to act (ISeatedGame::GetSeatActions is not empty) has that long: when the
     * time is over, StepComputers() makes one move for it, and the seat stays the member's. A seat's time starts when it comes to have
     * actions and starts again only when the seat itself moves and still has some, so no other seat and nothing a client does to its
     * connection (a refused action, a drop, a return) can move it. A dropped player's time runs on.
     */
    class Room {
    public:
        /// @param factory Makes the game at Start(); a room made without one can only stay in the lobby (Start gives `internal_error`).
        Room(String code, SeatedGameInfo info, RandomFn random, SeatedGameFactory factory = {}, RoomTimings timings = {});

        /**
         * @brief A new member takes the lowest free seat. The first member is the host.
         *
         * @param name Untrusted; sanitised again (SanitizePlayerName). Names may repeat: the seat tells people apart.
         * @param account The account id of a verified ticket, opaque to the room; empty for a guest. The member keeps it while it is one.
         *        The lobby says only that a seat has an account, never which.
         * @return `bad_name`, `game_started` (the room is no longer in the lobby: only a member can return, by token), `room_full`,
         *         `account_in_room` (a member has the account already: one account, one seat), `internal_error` (no free token in a bounded
         *         number of tries: a broken RandomFn).
         */
        [[nodiscard]] std::expected<RoomMemberJoined, ControlError> AddMember(StringView name, RoomTime now, StringView account = {});

        /// Removes a member of a room in the lobby: the seat is free again, and when it was the host, the host passes to the human
        /// of the lowest seat. False (and nothing changes) for an unknown player or a room that has started (see Leave).
        bool RemoveMember(PlayerId player);

        /**
         * @brief Starts the game. Empty seats become computers.
         *
         * @param host Must be the host.
         * @param options The game's options (an object, from `create_room`, untrusted), handed to ISeatedGame::Start as they are; a view that
         *        is not valid is an empty object.
         * @return `not_in_room`, `not_host`, `game_started` (already started), `internal_error` (no factory, the factory gave no
         *         game or one with another seat count than the registry said), or the error of ISeatedGame::Start. On an error the
         *         room stays in the lobby, unchanged.
         */
        [[nodiscard]] std::expected<void, ControlError> Start(PlayerId host, RoomTime now, JsonView options = {});

        /**
         * @brief A member plays an action for its seat.
         *
         * @param now When the action arrived: the seat's next turn time counts from it. An action that comes after the seat's time is over
         *        and before StepComputers() moved for it is accepted.
         * @param version The game version the member saw; must equal GetGameVersion().
         * @param action Untrusted; checked by the game.
         * @return the outcome of the action (public information), or `not_in_room`, `not_started`, `stale_action`, `not_your_turn`
         *         (also for a member who is away), or the game's own error (`illegal_action`, `invalid_params`). Nothing changes on an
         *         error. When the action ends the game the phase becomes Finished.
         */
        [[nodiscard]] std::expected<UniquePtr<SeatedOutcome>, ControlError> PerformAction(PlayerId player, RoomTime now, uint64_t version, JsonView action);

        /// What the member's seat may see now (`not_in_room`, `not_started`)
        [[nodiscard]] std::expected<UniquePtr<SeatedView>, ControlError> GetSeatView(PlayerId player) const;

        /// What the member's seat may send now (`not_in_room`, `not_started`)
        [[nodiscard]] std::expected<UniquePtr<SeatedActions>, ControlError> GetSeatActions(PlayerId player) const;

        /// How long the member's seat has left before the computer moves for it: rounded up to a millisecond, from 0 to the turn limit.
        /// Nothing without a limit, for an unknown player, and while the seat has nothing to do or the game is not being played
        [[nodiscard]] Optional<std::chrono::milliseconds> GetTurnTimeLeft(PlayerId player, RoomTime now) const;

        /// The version of the game, 0 before the start
        [[nodiscard]] uint64_t GetGameVersion() const;

        /// The connection of a member dropped. Only in a room that has started (in the lobby the member is removed instead); false
        /// for an unknown player or in the lobby. The seat is kept for the grace, then a computer plays it.
        bool MarkAway(PlayerId player, RoomTime now);

        /// The member returns with its token: control of the seat comes back at once. When no connected human was left to host, the
        /// returning member becomes the host. `not_in_room`, `bad_token`.
        [[nodiscard]] std::expected<void, ControlError> MarkReturned(PlayerId player, StringView token);

        /// True when a computer plays @p seat now: nobody holds it, or its player has been away for the grace or longer. Never in the lobby.
        [[nodiscard]] bool IsSeatComputerControlled(int seat, RoomTime now) const;

        /**
         * @brief Makes one move for a computer-controlled seat or for a member's seat whose turn time is over, if the game wants one and the
         * delay has passed.
         *
         * A member moved for this way stays a member on its seat (IsSeatComputerControlled and the lobby do not change). The delay counts
         * from the start and from the last move made here. The move goes through ISeatedGame::PerformSeatAction, like a
         * person's, and is atomic. A computer choice that the game refuses is logged as an error and not retried in this call (the
         * call gives false and tries no other seat), so a misbehaving game cannot loop. A seat whose game writes no complete object is logged and
         * skipped (the next seat is tried).
         *
         * @return whether a move was made
         */
        bool StepComputers(RoomTime now);

        /// A member leaves for good. In the lobby it is removed (RemoveMember); in a game the seat is played by a computer from now on.
        /// False for an unknown player.
        bool Leave(PlayerId player);

        /// True when the room should be closed: in the lobby when it is empty; after the start when no human is left, or every human
        /// has been away for the abandoned timeout or longer.
        [[nodiscard]] bool ShouldClose(RoomTime now) const;

        /// The member that has @p token. Compares in time that does not depend on how much of the token is right. Untrusted input.
        [[nodiscard]] Optional<PlayerId> FindByToken(StringView token) const;

        /**
         * @brief Moves a member of a room in the lobby to a free seat.
         *
         * @param seat Untrusted, any integer.
         * @return `not_in_room` (unknown player), `game_started`, `invalid_seat` (outside 0..seatCount-1), `seat_taken` (by another
         *         member). The seat the member already has is a success that changes nothing.
         */
        [[nodiscard]] std::expected<void, ControlError> ChooseSeat(PlayerId player, int64_t seat);

        [[nodiscard]] bool IsHost(PlayerId player) const;
        [[nodiscard]] Optional<int> GetSeatOf(PlayerId player) const;
        /// The player on @p seat, or nullopt when nobody is
        [[nodiscard]] Optional<PlayerId> GetPlayerAt(int seat) const;
        [[nodiscard]] bool HasMember(PlayerId player) const;
        /// Whether the member is in the room with an account; false for an unknown player
        [[nodiscard]] bool HasAccount(PlayerId player) const;

        /// The account of a member; empty for a guest and for an unknown player. In no message and no log line. Good until the next change of the room
        [[nodiscard]] StringView GetAccountOf(PlayerId player) const;

        /// What a `lobby` message says now
        [[nodiscard]] LobbySnapshot GetLobbySnapshot() const;

        /// Makes a start keep the match for the records (.claude/rules/rooms-records.md): who holds each seat and an id, which only such a room
        /// draws from its RandomFn, after the game's seed. Nothing is kept of a start without any account. Before Start()
        void KeepMatchRecord() {
            _keepsRecord = true;
        }

        /**
         * @brief The match to be settled, as it stands now: finished or not, the game's result and how each seat ends it. Once: later calls and a
         * room that keeps no match give nothing. When a match has to be settled is the caller's to judge.
         *
         * A result of the game that is no complete object is logged and left out.
         */
        [[nodiscard]] Optional<SeatedMatch> TakeMatch();

        /// The public number of the record of @p account, shown beside its member's seat
        void SetAccountNumber(StringView account, Optional<int64_t> number);

        /// Forgets @p account: its member stays on the seat as a guest, and the match that is kept no longer names it
        void DetachAccount(StringView account);

        /// Whether the room is listed for `list_rooms` (the host's choice at `create_room`). Not part of the lobby snapshot, so
        /// it never moves the lobby revision. A room is private until this is set.
        void SetPublic(bool isPublic) {
            _public = isPublic;
        }

        [[nodiscard]] bool IsPublic() const {
            return _public;
        }

        /// What a `rooms` entry says now: the code, the host's name (empty when no human is left to host), the humans, the seat
        /// count, whether the game has started, the public options, the turn limit. Whether the room may be listed is the hub's to judge.
        [[nodiscard]] RoomListing GetListing() const;

        /**
         * @brief Keeps the public part of the room's `options` (from `create_room`, untrusted) for the lobby: the members whose key is
         *        in `SeatedGameInfo::publicOptions` and whose value is a boolean or an integer, at most kMaxLobbyOptions. Anything
         *        else is left out, never refused (the game judges the options at `Start`). They are kept as the compact text of an
         *        object in alphabetical key order, whatever the order of @p options or of `publicOptions`. Bumps the lobby revision
         *        only when that text changed.
         */
        void SetLobbyOptions(JsonView options);

        /// Grows with every change that GetLobbySnapshot shows (a join, a leave, a seat, the host, the phase, an away or a return); a call
        /// that changes nothing leaves it as it is. Never goes back.
        [[nodiscard]] uint64_t GetLobbyRevision() const {
            return _lobbyRevision;
        }

        [[nodiscard]] RoomPhase GetPhase() const {
            return _phase;
        }

        /// True when no member is in the room
        [[nodiscard]] bool IsEmpty() const {
            return _members.empty();
        }

        [[nodiscard]] size_t GetMemberCount() const {
            return _members.size();
        }

        [[nodiscard]] const String& GetCode() const {
            return _code;
        }

        [[nodiscard]] const SeatedGameInfo& GetGameInfo() const {
            return _info;
        }

    private:
        struct Member {
            PlayerId id = 0;
            String name;
            String token;
            /// The account id, empty for a guest. In no message and no log line
            String account;
            /// The public number of the account's record, when it is known
            Optional<int64_t> number;
            int seat = 0;
            /// Whether the connection of the member is up (always true in the lobby: a dropped connection removes the member)
            bool connected = true;
            /// Since when the connection is down; meaningful only while connected is false
            RoomTime awaySince{};
            /// When the seat's turn time is over; nothing without a limit and while the seat has nothing to do (UpdateTurnClocks)
            Optional<RoomTime> turnEnd;
        };

        /// One seat of the match as it started
        struct RosterSeat {
            /// 0 for a seat a computer played from the start
            PlayerId player = 0;
            String account;
        };

        struct Roster {
            String id;
            Vector<RosterSeat> seats;
        };

        void TakeRoster();
        [[nodiscard]] String ReadMatchResult();
        [[nodiscard]] const Member* FindMember(PlayerId player) const;
        [[nodiscard]] Member* FindMember(PlayerId player);
        [[nodiscard]] Optional<int> FindLowestFreeSeat() const;
        void EraseMember(PlayerId player);
        void FinishIfDone();
        /// Brings the turn clocks up to the game after a change of it, and only then: asking a game for actions allocates, and an idle tick
        /// must not. A seat with nothing to do loses its clock; a seat without one that has to act gets a full one, and so does @p mover,
        /// the seat that made the change, when it still has to act; every other running clock stays
        void UpdateTurnClocks(RoomTime now, Optional<int> mover);
        [[nodiscard]] bool IsTurnTimeOver(int seat, RoomTime now) const;
        void PassHost();
        void BumpLobbyRevision();

        String _code;
        SeatedGameInfo _info;
        RandomFn _random;
        SeatedGameFactory _factory;
        RoomTimings _timings;
        UniquePtr<ISeatedGame> _game;
        RoomTime _lastComputerMove{};
        RoomPhase _phase = RoomPhase::Lobby;
        Vector<Member> _members;
        PlayerId _nextPlayer = 1;
        /// 0 when no human is left
        PlayerId _host = 0;
        uint64_t _lobbyRevision = 1;
        /// The public options the lobby shows (SetLobbyOptions): the text of an object, empty when there are none
        String _lobbyOptions;
        /// The text and the tape of the document the room makes itself (a computer's action, the empty `options`): kept so a move
        /// reuses their capacity. The tape borrows the text, so they are written and read in one call and never outlive it
        String _scratchText;
        JsonTape _scratchTape;
        bool _public = false;
        bool _keepsRecord = false;
        /// The match that is not settled yet; nothing when there is none to settle
        Optional<Roster> _roster;
    };

}  // namespace BECore
