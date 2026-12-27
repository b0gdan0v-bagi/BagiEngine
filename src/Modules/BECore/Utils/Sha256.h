#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    using Sha256Digest = Array<uint8_t, 32>;

    /// SHA-256 (FIPS 180-4) of @p data
    [[nodiscard]] Sha256Digest Sha256(Span<const uint8_t> data);

    /// `Sha256` of data that arrives in pieces, so that a large file is never held whole
    class Sha256Hasher {
    public:
        static constexpr size_t kBlockSize = 64;

        Sha256Hasher();

        void Update(Span<const uint8_t> data);

        /// The digest of everything given so far; more may follow
        [[nodiscard]] Sha256Digest Finish() const;

    private:
        Array<uint32_t, 8> _state;
        /// The bytes that do not fill a block yet
        Array<uint8_t, kBlockSize> _pending{};
        size_t _pendingSize = 0;
        /// Of the whole blocks already in _state
        size_t _hashedBytes = 0;
    };

    /// @p digest as its 64 lower-case hex digits
    [[nodiscard]] String Sha256Hex(const Sha256Digest& digest);

    /// HMAC-SHA256 (RFC 2104) of @p data under @p key, which may have any length
    [[nodiscard]] Sha256Digest HmacSha256(Span<const uint8_t> key, Span<const uint8_t> data);

    /**
     * @brief Equality of two byte spans, for a MAC or another secret compared with a peer's bytes
     *
     * The time depends on the lengths only, never on where the bytes differ: an early exit would let a peer find a MAC byte by byte.
     */
    [[nodiscard]] bool ConstantTimeEquals(Span<const uint8_t> a, Span<const uint8_t> b);

}  // namespace BECore
