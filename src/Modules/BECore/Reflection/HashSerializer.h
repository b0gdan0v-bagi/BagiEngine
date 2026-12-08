#pragma once

#include <BECore/Reflection/CanonicalSerializer.h>
#include <BECore/Reflection/TypeDesc.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/StringUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// A writer that keeps only a hash (64-bit FNV-1a) of the canonical stream of the calls made on it, so two values saved alike hash alike with nothing allocated by
    /// it. The hash is a stored format, as the stream is (CanonicalSerializer)
    class HashSerializer final : public CanonicalSerializer {
    public:
        [[nodiscard]] uint64_t Hash() const {
            return _hash;
        }

    protected:
        void AddBytes(const void* data, size_t size) override;

    private:
        uint64_t _hash = StringUtils::kHashOffset;
    };

    /// Whether a value of this type is, or holds at any depth, a pointer to an object
    [[nodiscard]] bool HoldsObjectPointer(const TypeDesc& desc);

}  // namespace BECore
