#include "RoomCode.h"

#include <BECore/Utils/HexText.h>
#include <Rooms/RoomLimits.h>

namespace BECore {

    namespace {

        constexpr size_t kBitsPerCodeChar = 5;
        constexpr uint64_t kCodeCharMask = (uint64_t{1} << kBitsPerCodeChar) - 1;
        static_assert(RoomLimits::kRoomCodeAlphabet.size() == (size_t{1} << kBitsPerCodeChar), "5 bits pick one character exactly");
        static_assert(RoomLimits::kRoomCodeLength * kBitsPerCodeChar <= 64, "a code comes from one word");

        /// The high half first
        void AppendHex(String& out, uint64_t word) {
            AppendHexWord(out, static_cast<uint32_t>(word >> 32U));
            AppendHexWord(out, static_cast<uint32_t>(word));
        }

    }  // namespace

    String GenerateRoomCode(const RandomFn& random) {
        const uint64_t word = random();
        String code;
        code.reserve(RoomLimits::kRoomCodeLength);
        for (size_t i = 0; i < RoomLimits::kRoomCodeLength; ++i) {
            code.push_back(RoomLimits::kRoomCodeAlphabet[static_cast<size_t>((word >> (i * kBitsPerCodeChar)) & kCodeCharMask)]);
        }
        return code;
    }

    Optional<String> NormalizeRoomCode(StringView text) {
        if (text.size() != RoomLimits::kRoomCodeLength) {
            return std::nullopt;
        }
        String code;
        code.reserve(text.size());
        for (const char c : text) {
            const char upper = (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
            if (RoomLimits::kRoomCodeAlphabet.find(upper) == StringView::npos) {
                return std::nullopt;
            }
            code.push_back(upper);
        }
        return code;
    }

    String GenerateToken(const RandomFn& random) {
        String token;
        token.reserve(RoomLimits::kTokenLength);
        AppendHex(token, random());
        AppendHex(token, random());
        return token;
    }

    bool IsWellFormedToken(StringView text) {
        return IsLowerHex(text, RoomLimits::kTokenLength);
    }

}  // namespace BECore
