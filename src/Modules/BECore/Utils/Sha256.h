#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    using Sha256Digest = Array<uint8_t, 32>;

    /// SHA-256 (FIPS 180-4) of @p data
    [[nodiscard]] Sha256Digest Sha256(Span<const uint8_t> data);

    /// HMAC-SHA256 (RFC 2104) of @p data under @p key, which may have any length
    [[nodiscard]] Sha256Digest HmacSha256(Span<const uint8_t> key, Span<const uint8_t> data);

    /**
     * @brief Equality of two byte spans, for a MAC or another secret compared with a peer's bytes
     *
     * The time depends on the lengths only, never on where the bytes differ: an early exit would let a peer find a MAC byte by byte.
     */
    [[nodiscard]] bool ConstantTimeEquals(Span<const uint8_t> a, Span<const uint8_t> b);

}  // namespace BECore
