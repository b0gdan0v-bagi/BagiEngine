#pragma once

#include <Apps/IControllableApp.h>
#include <Apps/SeatedAnswers.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>

namespace BECore {

    /// Error codes of a seated game, beside AppControlErrors (a game uses kIllegalAction of that one for a move the rules refuse)
    namespace SeatedGameErrors {
        /// The seat is well-formed but it is not the seat's turn to act
        inline constexpr StringView kNotYourTurn = "not_your_turn";
        /// The seat number is outside 0..GetSeatCount()-1
        inline constexpr StringView kInvalidSeat = "invalid_seat";
    }  // namespace SeatedGameErrors

    /**
     * @brief A turn-based game for several seats where each seat may see only its own part of the state (cards in hand, a hidden
     * tile rack). The contract between a game and a room server: the server owns the game, every client is a seat.
     *
     * Unlike IControllableApp (one controller sees everything), everything here is per seat:
     *  - GetSeatView() is what that seat may see and must contain **no hidden information** of the other seats, not even in
     *    a field a client does not draw: the server sends the view to the client as it is;
     *  - ChooseComputerAction() is how a computer plays an empty or abandoned seat. The server sends the result through
     *    PerformSeatAction() like a person's action, so a computer cannot do what a seat may not.
     *
     * The answers are the game's own `BE_CLASS` structs derived from SeatedView, SeatedAction and SeatedOutcome (Apps/SeatedAnswers.h);
     * the server writes them through the generated `WriteJson` and needs no game type. A view holds no hidden part of another seat in any
     * field. ChooseComputerAction() writes the action as the text a client would send: the room tapes it and hands the view to
     * PerformSeatAction(), so a computer has no second way in.
     *
     * Everything that comes from a client (the seat number of a message, `options`, `action`) is untrusted: read it with the
     * checked helpers of BECore/Control/ControlParams.h (`GetParamString`, `GetParamInt`, `FindParam`), range-check numbers as
     * int64_t before narrowing and answer a bad value with an error, not an assert. A seat number may be any
     * integer: the methods answer invalid_seat for one outside the range.
     *
     * One thread at a time: the server serializes every call. Not a BE_CLASS: no scene, no reflection; a game is created by name
     * through SeatedGameRegistry (Apps/SeatedGameRegistry.h).
     */
    class ISeatedGame {
    public:
        virtual ~ISeatedGame() = default;

        /// How many seats the game has (fixed for the life of the object)
        [[nodiscard]] virtual int GetSeatCount() const = 0;

        /**
         * @brief Starts a new game (deals, sets the first turn). The same seed gives the same game.
         *
         * @param options An object whose members are the game's (rules variant, ...); it comes from a client and may be empty. A view
         *        valid for the call only: copy what is kept.
         * @return invalid_params for a member that is malformed; the game is then unchanged.
         */
        virtual std::expected<void, ControlError> Start(uint64_t seed, JsonView options) = 0;

        /**
         * @brief What @p seat may see now: its own hidden parts, public parts, the count of the hidden parts of the others.
         *
         * Never the hidden parts of another seat. Valid before Start() too (then a view with no content is fine). Non-null on success.
         * invalid_seat for a seat out of range.
         */
        [[nodiscard]] virtual std::expected<UniquePtr<SeatedView>, ControlError> GetSeatView(int seat) const = 0;

        /**
         * @brief What @p seat may send now, a list that is written as a JSON array; each element, once written as JSON, is accepted as is
         * by PerformSeatAction() (the client sends back what it read).
         *
         * Empty when the seat cannot act (not its turn, the game is finished or not started). A list that is not empty means the seat has
         * to act: a room with a turn limit starts the seat's time on it. Any room may have one (the server's, or the one its host asked
         * for), so every seated game has to be ready for it. Non-null on success, also when empty. invalid_seat for a seat out of range.
         */
        [[nodiscard]] virtual std::expected<UniquePtr<SeatedActions>, ControlError> GetSeatActions(int seat) const = 0;

        /**
         * @brief Applies @p action for @p seat after checking it is the seat's to make.
         *
         * An applied action has to be progress: a room with a turn limit gives the actor its full time again after every one, so a seat
         * that is offered optional or endlessly repeatable actions can keep its turn for ever.
         *
         * @param action An object from a client, a view valid for the call only. Malformed (no `type`, wrong types): invalid_params.
         * @return What the action did (public information only, it may be sent to every seat), or an error:
         *         not_your_turn when the seat cannot act now, illegal_action when the action is well-formed but the rules
         *         refuse it (including a card that belongs to another seat). Nothing changes on an error.
         */
        virtual std::expected<UniquePtr<SeatedOutcome>, ControlError> PerformSeatAction(int seat, JsonView action) = 0;

        /**
         * @brief Writes the action a computer would send for @p seat now: exactly one complete object, the same text a client would send.
         *
         * Asked for the seats a computer plays, and once for a person's seat whose turn time ran out: that seat stays the person's, so the
         * game must not treat it as a computer's from then on. A seat that has actions and gets no move here is never moved on.
         *
         * @return false when the seat cannot act now or is out of range; whatever was written is then dropped. What is written has to be
         *         accepted by PerformSeatAction() for the same seat.
         */
        [[nodiscard]] virtual bool ChooseComputerAction(int seat, JsonWriter& action) const = 0;

        /// True once the game is over; then no seat has an action
        [[nodiscard]] virtual bool IsFinished() const = 0;

        /**
         * @brief Writes what the game's record rule (Apps/SeatedRecords.h) needs of the match as it stands, finished or not (IsFinished() tells):
         * exactly one object.
         *
         * Read by a server that keeps records. The text goes to the rule only, never to a client, so it may hold what no view does.
         *
         * @return false (the default) when the game has nothing to tell; whatever was written is then dropped.
         */
        [[nodiscard]] virtual bool WriteMatchResult(JsonWriter& /*result*/) const {
            return false;
        }

        /// Grows with every committed action and with Start(); never goes back. The server compares it to detect a stale action
        [[nodiscard]] virtual uint64_t GetStateVersion() const = 0;
    };

}  // namespace BECore
