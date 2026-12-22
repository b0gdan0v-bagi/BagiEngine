#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// Text in a fixed buffer, cut at its end: for a signal or an assert handler, which may not allocate. Every call is async-signal-safe
    template <size_t Capacity>
    class TelemetryCrashText {
    public:
        void Clear() {
            _size = 0;
        }

        /// As it is
        void Append(StringView text) {
            for (const char character : text) {
                Push(character);
            }
        }

        /// With every control character, the line ends too, as a space: what was one value stays one line
        void AppendOneLine(StringView text) {
            for (const char character : text) {
                Push(static_cast<unsigned char>(character) < ' ' ? ' ' : character);
            }
        }

        /// In @p base 10 or 16, with zeroes on the left up to @p width digits
        void AppendNumber(uint64_t value, uint32_t base = 10, uint32_t width = 1) {
            constexpr char kDigits[] = "0123456789ABCDEF";
            constexpr size_t kMostDigits = 20;
            char reversed[kMostDigits];
            size_t count = 0;
            do {
                reversed[count++] = kDigits[value % base];
                value /= base;
            } while (count < kMostDigits && (value != 0 || count < width));
            while (count > 0) {
                Push(reversed[--count]);
            }
        }

        [[nodiscard]] StringView View() const {
            return StringView(_text, _size);
        }

    private:
        void Push(char character) {
            if (_size < Capacity) {
                _text[_size++] = character;
            }
        }

        char _text[Capacity];
        size_t _size = 0;
    };

}  // namespace BECore
