#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// Appends @p value little-endian
    inline void AppendU16(Vector<uint8_t>& out, uint16_t value) {
        out.push_back(static_cast<uint8_t>(value & 0xFF));
        out.push_back(static_cast<uint8_t>(value >> 8));
    }

    /// Appends @p value little-endian
    inline void AppendU32(Vector<uint8_t>& out, uint32_t value) {
        AppendU16(out, static_cast<uint16_t>(value & 0xFFFF));
        AppendU16(out, static_cast<uint16_t>(value >> 16));
    }

    /// The little-endian value at @p bytes. Unchecked: the caller knows both bytes are there (ByteCursor checks)
    [[nodiscard]] inline uint16_t LoadU16(const uint8_t* bytes) {
        return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
    }

    /// The little-endian value at @p bytes. Unchecked: the caller knows all four bytes are there (ByteCursor checks)
    [[nodiscard]] inline uint32_t LoadU32(const uint8_t* bytes) {
        return static_cast<uint32_t>(LoadU16(bytes)) | (static_cast<uint32_t>(LoadU16(bytes + sizeof(uint16_t))) << 16);
    }

    /**
     * @brief Reads bytes that may be cut short or hostile, front to back
     *
     * A read that does not fit is refused: it moves nothing and leaves its value as it was. The bytes are viewed, not owned.
     */
    class ByteCursor {
    public:
        explicit ByteCursor(Span<const uint8_t> bytes) : _bytes(bytes) {}

        /// The bytes read so far
        [[nodiscard]] size_t Position() const {
            return _position;
        }

        /// The bytes not read yet
        [[nodiscard]] size_t Left() const {
            return _bytes.size() - _position;
        }

        [[nodiscard]] bool ReadU8(uint8_t& value) {
            const Optional<Span<const uint8_t>> taken = Take(sizeof(uint8_t));
            if (!taken) {
                return false;
            }
            value = taken->front();
            return true;
        }

        [[nodiscard]] bool ReadU16(uint16_t& value) {
            const Optional<Span<const uint8_t>> taken = Take(sizeof(uint16_t));
            if (!taken) {
                return false;
            }
            value = LoadU16(taken->data());
            return true;
        }

        [[nodiscard]] bool ReadU32(uint32_t& value) {
            const Optional<Span<const uint8_t>> taken = Take(sizeof(uint32_t));
            if (!taken) {
                return false;
            }
            value = LoadU32(taken->data());
            return true;
        }

        /// The next @p count bytes, left unread
        [[nodiscard]] Optional<Span<const uint8_t>> Peek(size_t count) const {
            // Not `_position + count`: a count from a file may wrap it around
            if (count > Left()) {
                return std::nullopt;
            }
            return _bytes.subspan(_position, count);
        }

        /// The next @p count bytes, read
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
