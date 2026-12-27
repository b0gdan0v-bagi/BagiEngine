#pragma once

namespace BECore {

    /**
     * @brief The waits between the retries of something that fails: each twice the one before, up to a limit
     *
     * It only counts: the caller keeps the deadline on its own clock. @p TDuration is a `std::chrono` duration or a plain number.
     */
    template <typename TDuration>
    class Backoff {
    public:
        /// A @p first above @p max is cut to it; a zero @p first never grows
        constexpr Backoff(TDuration first, TDuration max) : _first(first < max ? first : max), _max(max), _next(_first) {}

        /// The wait to use now; the one after it is longer
        [[nodiscard]] constexpr TDuration Next() {
            const TDuration now = _next;
            // Compared with what is left to the limit: doubling first could overflow
            _next = _next < _max - _next ? TDuration(_next + _next) : _max;
            return now;
        }

        /// Back to the first wait, after a success
        constexpr void Reset() {
            _next = _first;
        }

    private:
        TDuration _first;
        TDuration _max;
        TDuration _next;
    };

}  // namespace BECore
