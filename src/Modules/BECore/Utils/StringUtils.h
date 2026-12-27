#pragma once

#include <BECore/Types/Types.h>
#include <charconv>
#include <cstdint>
#include <type_traits>

namespace BECore {

    class StringUtils {
    public:
        using SmallStrVector = SmallVector<StringView, 4>;

        static constexpr uint64_t kHashOffset = 14695981039346656037ULL;
        static constexpr uint64_t kHashPrime = 1099511628211ULL;

        /// Views into `str`, which must outlive them; an empty string gives no part, every delimiter ends a part (so "a," gives "a" and "").
        static SmallStrVector Split(StringView str, char delimiter);

        /// The parts of @p range with @p separator between each two. An empty part is kept with its separators: a loop that adds the
        /// separator only when the text so far is not empty differs from this when the first part is empty
        template <typename TRange>
        [[nodiscard]] static String Join(const TRange& range, StringView separator) {
            return Join(range, separator, [](const auto& item) -> const auto& { return item; });
        }

        /// `Join` of what @p projection gives for each element (anything that converts to `StringView`)
        template <typename TRange, typename TProjection>
        [[nodiscard]] static String Join(const TRange& range, StringView separator, TProjection projection) {
            String joined;
            bool first = true;
            for (const auto& item : range) {
                if (!first) {
                    joined.append(separator.data(), separator.size());
                }
                first = false;
                const auto& projected = projection(item);
                const StringView part(projected);
                joined.append(part.data(), part.size());
            }
            return joined;
        }

        /// FNV-1a, 64 bit, over the bytes of the text: the same value whether `char` is signed or not.
        static constexpr uint64_t GetHash(StringView sv) noexcept {
            uint64_t hash = kHashOffset;
            for (const char c : sv) {
                hash ^= static_cast<uint8_t>(c);
                hash *= kHashPrime;
            }
            return hash;
        }

        /// The number the whole of @p text spells (`std::from_chars`: no spaces, no leading `+`, decimal); nullopt for anything else
        /// or a value out of the range of @p T. Never allocates.
        template <typename T>
        requires(std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) static Optional<T> ParseNumber(StringView text) noexcept {
            T value{};
            const char* const end = text.data() + text.size();
            const auto [last, error] = std::from_chars(text.data(), end, value);
            if (error != std::errc{} || last != end || text.empty()) {
                return std::nullopt;
            }
            return value;
        }

        static constexpr uint64_t GetEmptyHash() noexcept {
            return kHashOffset;
        }

        /// One FNV-1a step over a whole word: for a hash of values (ids, numbers), not of their bytes
        static constexpr uint64_t FoldHash(uint64_t hash, uint64_t word) noexcept {
            return (hash ^ word) * kHashPrime;
        }

        /// FNV-1a over bytes, equal to `GetHash` of the same bytes; the hash of an earlier run of bytes as @p seed continues it
        static constexpr uint64_t HashBytes(Span<const uint8_t> bytes, uint64_t seed = kHashOffset) noexcept {
            uint64_t hash = seed;
            for (const uint8_t byte : bytes) {
                hash = FoldHash(hash, byte);
            }
            return hash;
        }

        /// The bytes of @p text, a view of it
        static Span<const uint8_t> AsBytes(StringView text) noexcept {
            return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
        }
    };

}  // namespace BECore
