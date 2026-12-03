#include "Base64.h"

namespace BECore {

    namespace {

        constexpr StringView kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        constexpr StringView kUrlAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        constexpr char kPadding = '=';
        constexpr size_t kGroupBytes = 3;
        constexpr size_t kGroupChars = 4;
        constexpr uint32_t kSixBits = 0x3F;
        constexpr uint32_t kByte = 0xFF;
        constexpr size_t kMaxPadding = 2;
        constexpr uint8_t kNoValue = 0xFF;

        using Values = Array<uint8_t, 256>;

        /// The six bits of each character of @p alphabet, kNoValue for a character outside it
        constexpr Values MakeValues(StringView alphabet) {
            Values values{};
            for (uint8_t& value : values) {
                value = kNoValue;
            }
            for (size_t i = 0; i < alphabet.size(); ++i) {
                values[static_cast<uint8_t>(alphabet[i])] = static_cast<uint8_t>(i);
            }
            return values;
        }

        constexpr Values kValues = MakeValues(kAlphabet);
        constexpr Values kUrlValues = MakeValues(kUrlAlphabet);

        /// Appends the characters of @p data to @p encoded: whole groups, then 2 or 3 characters for 1 or 2 bytes left over
        void AppendCharacters(String& encoded, Span<const uint8_t> data, StringView alphabet) {
            size_t index = 0;
            for (; index + kGroupBytes <= data.size(); index += kGroupBytes) {
                const uint32_t group = (static_cast<uint32_t>(data[index]) << 16) | (static_cast<uint32_t>(data[index + 1]) << 8) | data[index + 2];
                encoded.push_back(alphabet[(group >> 18) & kSixBits]);
                encoded.push_back(alphabet[(group >> 12) & kSixBits]);
                encoded.push_back(alphabet[(group >> 6) & kSixBits]);
                encoded.push_back(alphabet[group & kSixBits]);
            }

            const size_t rest = data.size() - index;
            if (rest > 0) {
                uint32_t group = static_cast<uint32_t>(data[index]) << 16;
                if (rest == 2) {
                    group |= static_cast<uint32_t>(data[index + 1]) << 8;
                }
                encoded.push_back(alphabet[(group >> 18) & kSixBits]);
                encoded.push_back(alphabet[(group >> 12) & kSixBits]);
                if (rest == 2) {
                    encoded.push_back(alphabet[(group >> 6) & kSixBits]);
                }
            }
        }

        /// Decodes characters without padding into @p data; false, with @p data empty, for what no encoder writes
        bool DecodeCharacters(StringView text, const Values& values, Vector<uint8_t>& data) {
            data.clear();
            const size_t rest = text.size() % kGroupChars;
            if (rest == 1) {
                return false;
            }

            data.resize(text.size() / kGroupChars * kGroupBytes + (rest > 0 ? rest - 1 : 0));
            uint32_t group = 0;
            size_t next = 0;
            for (size_t i = 0; i < text.size(); ++i) {
                const uint8_t value = values[static_cast<uint8_t>(text[i])];
                if (value == kNoValue) {
                    data.clear();
                    return false;
                }
                group = (group << 6) | value;
                if (i % kGroupChars == kGroupChars - 1) {
                    data[next++] = static_cast<uint8_t>((group >> 16) & kByte);
                    data[next++] = static_cast<uint8_t>((group >> 8) & kByte);
                    data[next++] = static_cast<uint8_t>(group & kByte);
                    group = 0;
                }
            }

            // A short last group holds 12 or 18 bits for 1 or 2 bytes
            if (rest > 0) {
                const uint32_t unused = rest == 2 ? 4 : 2;
                if ((group & ((1u << unused) - 1)) != 0) {
                    data.clear();
                    return false;
                }
                group >>= unused;
                if (rest == 3) {
                    data[next++] = static_cast<uint8_t>((group >> 8) & kByte);
                }
                data[next] = static_cast<uint8_t>(group & kByte);
            }
            return true;
        }

    }  // namespace

    String Base64Encode(Span<const uint8_t> data) {
        String encoded;
        encoded.reserve((data.size() + kGroupBytes - 1) / kGroupBytes * kGroupChars);
        AppendCharacters(encoded, data, kAlphabet);
        while (encoded.size() % kGroupChars != 0) {
            encoded.push_back(kPadding);
        }
        return encoded;
    }

    bool Base64Decode(StringView text, Vector<uint8_t>& data) {
        data.clear();
        if (text.size() % kGroupChars != 0) {
            return false;
        }
        size_t padding = 0;
        while (padding < kMaxPadding && padding < text.size() && text[text.size() - 1 - padding] == kPadding) {
            ++padding;
        }
        return DecodeCharacters(text.substr(0, text.size() - padding), kValues, data);
    }

    String Base64UrlEncode(Span<const uint8_t> data) {
        String encoded;
        encoded.reserve((data.size() + kGroupBytes - 1) / kGroupBytes * kGroupChars);
        AppendCharacters(encoded, data, kUrlAlphabet);
        return encoded;
    }

    bool Base64UrlDecode(StringView text, Vector<uint8_t>& data) {
        return DecodeCharacters(text, kUrlValues, data);
    }

}  // namespace BECore
