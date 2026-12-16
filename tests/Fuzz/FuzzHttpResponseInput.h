#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <iterator>

namespace BECore::Fuzz::HttpResponseInput {

    // FuzzHttpResponse: the first byte picks the body limit (modulo the count), the second the size of the pieces the stream is also fed in, the rest is
    // the byte stream of the answer

    inline constexpr size_t kBodyLimits[] = {0, 1, 16, 256, 4096, 65536};
    inline constexpr size_t kBodyLimitCount = std::size(kBodyLimits);

    /// The bytes of a seed: the limit index, the piece size and the text of the answer
    inline Vector<uint8_t> Pack(size_t limitIndex, uint8_t pieceSize, StringView answer) {
        Vector<uint8_t> bytes;
        bytes.push_back(static_cast<uint8_t>(limitIndex));
        bytes.push_back(pieceSize);
        bytes.insert(bytes.end(), reinterpret_cast<const uint8_t*>(answer.data()), reinterpret_cast<const uint8_t*>(answer.data()) + answer.size());
        return bytes;
    }

}  // namespace BECore::Fuzz::HttpResponseInput
