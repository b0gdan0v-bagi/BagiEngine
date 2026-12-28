#include "EnvironmentFile.h"

#include <BECore/Utils/ByteStream.h>
#include <BECore/Utils/Sha256.h>
#include <bit>

namespace BECore {

    namespace {

        constexpr Array<uint8_t, 4> kMagic{'B', 'E', 'N', 'V'};
        /// The magic, the version, the width, the height, the level count and the key's length: six little-endian words, the first the magic
        constexpr size_t kWordBytes = sizeof(uint32_t);
        constexpr size_t kHeaderWords = 6;
        constexpr size_t kHeaderBytes = kHeaderWords * kWordBytes;
        constexpr size_t kCoefficientBytes = kShCoefficients * 3 * sizeof(float);
        constexpr size_t kTexelBytes = sizeof(uint16_t);
        constexpr size_t kDigestBytes = sizeof(Sha256Digest);
        constexpr size_t kKeyLengthOffset = 5 * kWordBytes;

        [[nodiscard]] bool HasMagic(Span<const uint8_t> file) {
            return file.size() >= kHeaderBytes && std::equal(kMagic.begin(), kMagic.end(), file.begin());
        }

        String HexDigest(Span<const uint8_t> data) {
            constexpr StringView kDigits = "0123456789abcdef";
            String hex;
            hex.reserve(kDigestBytes * 2);
            for (const uint8_t byte : Sha256(data)) {
                hex.push_back(kDigits[byte >> 4]);
                hex.push_back(kDigits[byte & 0x0F]);
            }
            return hex;
        }

    }  // namespace

    String CookedEnvironmentPath(StringView sourcePath) {
        return Format("{}.env", sourcePath);
    }

    String EnvironmentSourceKey(Span<const Span<const uint8_t>> sources) {
        String key = Format("env cook {} maxwidth {} levels {} sources {}", kEnvironmentCookVersion, kEnvironmentMaxWidth, kEnvironmentLevels, sources.size());
        for (const Span<const uint8_t> source : sources) {
            key += Format(" size {} sha256 {}", source.size(), HexDigest(source));
        }
        return key;
    }

    Vector<uint8_t> WriteEnvironmentFile(const EnvironmentData& data, StringView sourceKey) {
        ASSERT(data.Validate().has_value(), "an environment file is written from valid data");
        ASSERT(sourceKey.size() <= kEnvironmentMaxKeyLength, "the source key is within its limit");

        Vector<uint8_t> out;
        out.reserve(kHeaderBytes + sourceKey.size() + kCoefficientBytes + data.texels.size() * kTexelBytes + kDigestBytes);
        out.insert(out.end(), kMagic.begin(), kMagic.end());
        AppendU32(out, kEnvironmentFileVersion);
        AppendU32(out, data.width);
        AppendU32(out, data.height);
        AppendU32(out, data.levelCount);
        AppendU32(out, static_cast<uint32_t>(sourceKey.size()));
        out.insert(out.end(), sourceKey.begin(), sourceKey.end());
        for (const Vec3& coefficient : data.irradiance) {
            AppendU32(out, std::bit_cast<uint32_t>(coefficient.x));
            AppendU32(out, std::bit_cast<uint32_t>(coefficient.y));
            AppendU32(out, std::bit_cast<uint32_t>(coefficient.z));
        }
        for (const uint16_t texel : data.texels) {
            AppendU16(out, texel);
        }
        const Sha256Digest digest = Sha256({out.data(), out.size()});
        out.insert(out.end(), digest.begin(), digest.end());
        return out;
    }

    std::expected<EnvironmentData, String> ReadEnvironmentFile(Span<const uint8_t> file) {
        if (!HasMagic(file)) {
            return std::unexpected(String("not a cooked environment of the engine, or cut short"));
        }
        const uint32_t version = LoadU32(file.data() + kWordBytes);
        if (version != kEnvironmentFileVersion) {
            return std::unexpected(Format("the cooked environment has version {}, this build reads {}: cook it again", version, kEnvironmentFileVersion));
        }
        EnvironmentData data;
        data.width = LoadU32(file.data() + 2 * kWordBytes);
        data.height = LoadU32(file.data() + 3 * kWordBytes);
        data.levelCount = LoadU32(file.data() + 4 * kWordBytes);
        const uint32_t keyLength = LoadU32(file.data() + kKeyLengthOffset);

        // Every size below is checked against its limit before it is multiplied, and the total against the file's own length before any
        // allocation, so a damaged header cannot ask for memory the file does not hold
        if (data.height == 0 || data.height > kEnvironmentMaxWidth || data.width != data.height * 2 || data.width > kEnvironmentMaxWidth) {
            return std::unexpected(Format("the cooked environment is {} x {}: the width must be twice the height and at most {}", data.width, data.height, kEnvironmentMaxWidth));
        }
        if (data.levelCount == 0 || data.levelCount > kEnvironmentMaxLevels || data.levelCount > HdrImageMaxLevels(data.width, data.height)) {
            return std::unexpected(Format("the cooked environment names {} levels, {} x {} allows at most {}", data.levelCount, data.width, data.height, HdrImageMaxLevels(data.width, data.height)));
        }
        if (keyLength > kEnvironmentMaxKeyLength) {
            return std::unexpected(Format("the cooked environment's source key is {} bytes, the limit is {}", keyLength, kEnvironmentMaxKeyLength));
        }
        const uint64_t texelBytes = HdrImageTexelCount(data.width, data.height, data.levelCount) * kHdrImageComponents * kTexelBytes;
        const uint64_t expectedSize = kHeaderBytes + static_cast<uint64_t>(keyLength) + kCoefficientBytes + texelBytes + kDigestBytes;
        if (expectedSize != file.size()) {
            return std::unexpected(Format("the cooked environment is {} bytes, its header says {}", file.size(), expectedSize));
        }

        const size_t signedSize = file.size() - kDigestBytes;
        const Sha256Digest digest = Sha256(file.first(signedSize));
        if (!std::equal(digest.begin(), digest.end(), file.begin() + signedSize)) {
            return std::unexpected(String("the cooked environment is damaged: its digest does not match"));
        }

        size_t at = kHeaderBytes + keyLength;
        for (Vec3& coefficient : data.irradiance) {
            coefficient.x = std::bit_cast<float>(LoadU32(file.data() + at));
            coefficient.y = std::bit_cast<float>(LoadU32(file.data() + at + kWordBytes));
            coefficient.z = std::bit_cast<float>(LoadU32(file.data() + at + 2 * kWordBytes));
            at += 3 * kWordBytes;
        }
        data.texels.resize(static_cast<size_t>(texelBytes / kTexelBytes));
        for (uint16_t& texel : data.texels) {
            texel = LoadU16(file.data() + at);
            at += kTexelBytes;
        }
        if (const auto valid = data.Validate(); !valid) {
            return std::unexpected(valid.error());
        }
        return data;
    }

    Optional<String> ReadEnvironmentSourceKey(Span<const uint8_t> file) {
        if (!HasMagic(file)) {
            return std::nullopt;
        }
        const uint32_t keyLength = LoadU32(file.data() + kKeyLengthOffset);
        if (keyLength > kEnvironmentMaxKeyLength || keyLength > file.size() - kHeaderBytes) {
            return std::nullopt;
        }
        return String(reinterpret_cast<const char*>(file.data() + kHeaderBytes), keyLength);
    }

    bool HasEnvironmentSourceKey(Span<const uint8_t> file) {
        return ReadEnvironmentSourceKey(file).has_value();
    }

}  // namespace BECore
