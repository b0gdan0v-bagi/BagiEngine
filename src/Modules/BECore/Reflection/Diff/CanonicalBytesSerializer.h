#pragma once

#include <BECore/Reflection/CanonicalSerializer.h>
#include <BECore/Types/Types.h>
#include <EASTL/algorithm.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// A writer that keeps the canonical stream itself: what two saved values are compared by, since two hashes can be equal for two streams
    class CanonicalBytesSerializer final : public CanonicalSerializer {
    public:
        [[nodiscard]] bool SameBytes(const CanonicalBytesSerializer& other) const {
            return _bytes.size() == other._bytes.size() && eastl::equal(_bytes.begin(), _bytes.end(), other._bytes.begin());
        }

        /// Drops the stream and keeps its memory
        void Clear() {
            _bytes.clear();
        }

    protected:
        void AddBytes(const void* data, size_t size) override {
            const auto* bytes = static_cast<const uint8_t*>(data);
            _bytes.insert(_bytes.end(), bytes, bytes + size);
        }

    private:
        static constexpr size_t kInlineBytes = 256;

        // Not on the scratch arena: a hand-written Serialize may open a ScratchScope of its own, and a buffer that grew inside it would be given back with it
        SmallVector<uint8_t, kInlineBytes> _bytes;
    };

}  // namespace BECore
