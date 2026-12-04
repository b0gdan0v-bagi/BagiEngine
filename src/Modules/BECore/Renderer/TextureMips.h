#pragma once

#include <cstdint>
#include <limits>

namespace BECore {

    /// How many levels the mip chain of a texture may have, level 0 included. A limit: a backend makes no more than the size allows
    /// (MipChain::CountLevels()).
    class TextureMips {
    public:
        /// The whole chain, down to 1 x 1
        [[nodiscard]] static constexpr TextureMips Full() {
            return TextureMips(kEveryLevel);
        }

        /// Level 0 alone: for a picture that is only drawn 1:1 and would pay for levels nothing reads
        [[nodiscard]] static constexpr TextureMips None() {
            return TextureMips(1);
        }

        /// At most @p levels levels; 1 is no chain, and 0 counts as 1
        [[nodiscard]] static constexpr TextureMips Limited(uint32_t levels) {
            return TextureMips(levels > 0 ? levels : 1);
        }

        [[nodiscard]] constexpr uint32_t GetMaxLevels() const {
            return _maxLevels;
        }

        friend constexpr bool operator==(const TextureMips&, const TextureMips&) = default;

    private:
        static constexpr uint32_t kEveryLevel = std::numeric_limits<uint32_t>::max();

        explicit constexpr TextureMips(uint32_t maxLevels) : _maxLevels(maxLevels) {}

        uint32_t _maxLevels;
    };

}  // namespace BECore
