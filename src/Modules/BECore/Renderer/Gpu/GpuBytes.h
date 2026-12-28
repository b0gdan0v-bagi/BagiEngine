#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <type_traits>

namespace BECore {

    /// The bytes of @p value as they go to a device: a view of it, not a copy
    template <typename T>
    [[nodiscard]] Span<const std::byte> ByteSpanOf(const T& value) {
        static_assert(std::is_trivially_copyable_v<T>);
        return {reinterpret_cast<const std::byte*>(&value), sizeof(T)};
    }

    /// Would give the bytes of the span object, not of what it views: AsByteSpan() is meant
    template <typename T>
    void ByteSpanOf(Span<T>) = delete;

    /// The bytes of the elements @p values views
    template <typename T>
    [[nodiscard]] Span<const std::byte> AsByteSpan(Span<const T> values) {
        static_assert(std::is_trivially_copyable_v<T>);
        return {reinterpret_cast<const std::byte*>(values.data()), values.size() * sizeof(T)};
    }

}  // namespace BECore
