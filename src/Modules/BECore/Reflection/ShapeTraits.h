#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Containers.h>
#include <optional>
#include <variant>

/// Which wrapper a type is: one answer for the schema, the serialization and the walks over an object
namespace BECore::Detail {

    template <typename T>
    struct OptionalTraits {
        static constexpr bool kMatch = false;
    };

    template <typename T>
    struct OptionalTraits<Optional<T>> {
        static constexpr bool kMatch = true;
        using Value = T;
    };

    template <typename T>
    struct PairTraits {
        static constexpr bool kMatch = false;
    };

    template <typename A, typename B>
    struct PairTraits<Pair<A, B>> {
        static constexpr bool kMatch = true;
        using First = A;
        using Second = B;
    };

    template <typename T>
    struct VariantTraits {
        static constexpr bool kMatch = false;
    };

    template <typename... Ts>
    struct VariantTraits<Variant<Ts...>> {
        static constexpr bool kMatch = true;
    };

    template <typename T>
    struct PointerTraits {
        static constexpr bool kMatch = false;
    };

    template <typename T>
    struct PointerTraits<IntrusivePtr<T>> {
        static constexpr bool kMatch = true;
        using Pointee = T;
    };

    template <typename T>
    concept IsOptionalType = OptionalTraits<T>::kMatch;
    template <typename T>
    concept IsPairType = PairTraits<T>::kMatch;
    template <typename T>
    concept IsVariantType = VariantTraits<T>::kMatch;
    template <typename T>
    concept IsPointerType = PointerTraits<T>::kMatch;

}  // namespace BECore::Detail
