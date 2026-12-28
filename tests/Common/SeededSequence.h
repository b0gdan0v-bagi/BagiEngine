#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>

namespace BECore::Tests {

    /**
     * @brief A deterministic stream of well-mixed words (splitmix64), the same on every platform: what a seeded sequence test draws its operations from.
     *
     * The standard distributions differ between libraries, so a failing seed would not replay on another machine.
     */
    class SeededSequence {
    public:
        explicit SeededSequence(uint64_t seed) : _state(seed) {}

        uint64_t Next() {
            uint64_t z = (_state += 0x9E3779B97F4A7C15ULL);
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
            return z ^ (z >> 31);
        }

        /// A number from 0 to @p count - 1; @p count is not 0
        size_t Below(size_t count) {
            return static_cast<size_t>(Next() % count);
        }

        /// True @p times out of @p of
        bool Chance(size_t times, size_t of) {
            return Below(of) < times;
        }

        /// One element of a list that is not empty
        template <typename TList>
        decltype(auto) Pick(TList& list) {
            return list[Below(std::size(list))];
        }

    private:
        uint64_t _state;
    };

}  // namespace BECore::Tests
