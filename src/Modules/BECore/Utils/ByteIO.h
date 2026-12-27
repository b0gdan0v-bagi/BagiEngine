#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// Appends @p value to @p out, the low byte first
    inline void PutU16(Vector<uint8_t>& out, uint16_t value) {
        for (uint32_t shift = 0; shift < 16; shift += 8) {
            out.push_back(static_cast<uint8_t>((value >> shift) & 0xFF));
        }
    }

    /// Appends @p value to @p out, the low byte first
    inline void PutU32(Vector<uint8_t>& out, uint32_t value) {
        for (uint32_t shift = 0; shift < 32; shift += 8) {
            out.push_back(static_cast<uint8_t>((value >> shift) & 0xFF));
        }
    }

    /// The little-endian word at @p offset; the caller has checked that @p bytes holds all of it
    [[nodiscard]] inline uint16_t LoadU16(Span<const uint8_t> bytes, size_t offset) {
        return static_cast<uint16_t>(bytes[offset] | (bytes[offset + 1] << 8));
    }

    /// LoadU16 for a 32-bit word
    [[nodiscard]] inline uint32_t LoadU32(Span<const uint8_t> bytes, size_t offset) {
        uint32_t value = 0;
        for (uint32_t i = 0; i < sizeof(uint32_t); ++i) {
            value |= static_cast<uint32_t>(bytes[offset + i]) << (8 * i);
        }
        return value;
    }

    /// The cursor over bytes that may be damaged: a read that does not fit is refused and moves nothing. Owns no byte
    class ByteCursor {
    public:
        explicit ByteCursor(Span<const uint8_t> bytes) : _bytes(bytes) {}

        /// The bytes read so far
        [[nodiscard]] size_t Position() const {
            return _position;
        }

        [[nodiscard]] size_t Left() const {
            return _bytes.size() - _position;
        }

        [[nodiscard]] bool ReadU8(uint8_t& value) {
            if (Left() < sizeof(uint8_t)) {
                return false;
            }
            value = _bytes[_position++];
            return true;
        }

        [[nodiscard]] bool ReadU32(uint32_t& value) {
            if (Left() < sizeof(uint32_t)) {
                return false;
            }
            value = LoadU32(_bytes, _position);
            _position += sizeof(uint32_t);
            return true;
        }

        /// The next @p count bytes, which stay unread, or nothing when fewer are left
        [[nodiscard]] Optional<Span<const uint8_t>> Peek(size_t count) const {
            if (Left() < count) {
                return std::nullopt;
            }
            return _bytes.subspan(_position, count);
        }

        /// Peek that also reads the bytes
        [[nodiscard]] Optional<Span<const uint8_t>> Take(size_t count) {
            const Optional<Span<const uint8_t>> taken = Peek(count);
            if (taken) {
                _position += count;
            }
            return taken;
        }

    private:
        Span<const uint8_t> _bytes;
        size_t _position = 0;
    };

}  // namespace BECore
