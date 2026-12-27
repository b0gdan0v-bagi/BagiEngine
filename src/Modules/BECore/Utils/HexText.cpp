#include "HexText.h"

#include <BECore/Utils/AsciiText.h>
#include <random>

namespace BECore {

    namespace {

        constexpr StringView kDigits = "0123456789abcdef";
        constexpr size_t kDigitsPerWord = 2 * sizeof(uint32_t);
        constexpr uint32_t kDigitBits = 4;
        constexpr uint32_t kDigitMask = 0xF;

    }  // namespace

    void AppendHexWord(String& out, uint32_t word) {
        for (size_t i = kDigitsPerWord; i > 0; --i) {
            out.push_back(kDigits[(word >> ((i - 1) * kDigitBits)) & kDigitMask]);
        }
    }

    String RandomHex(size_t words) {
        std::random_device device;  //-NoStd: an id or a token must differ between runs; BECore/Random is the seeded, reproducible generator
        return RandomHex(words, [&device]() { return static_cast<uint32_t>(device()); });
    }

    String RandomHex(size_t words, FunctionRef<uint32_t()> source) {
        String text;
        text.reserve(words * kDigitsPerWord);
        for (size_t i = 0; i < words; ++i) {
            AppendHexWord(text, source());
        }
        return text;
    }

    bool IsLowerHex(StringView text, size_t length) {
        if (text.size() != length) {
            return false;
        }
        for (const char letter : text) {
            if (!AsciiText::IsDigit(letter) && (letter < 'a' || letter > 'f')) {
                return false;
            }
        }
        return true;
    }

}  // namespace BECore
