#pragma once

#include <BECore/Reflection/TypedRef.h>
#include <cstdint>

/**
 * @brief Written in the body of a reflected class: gives it an `operator==` that is `ReflectedEquals`, so `!=` too
 *
 * Through a reference to a class that has it, the dynamic types and every field of them are compared.
 *
 * @example
 *   struct Loadout {
 *       BE_CLASS(Loadout)
 *       BE_REFLECTED_EQUALITY(Loadout)
 *       BE_REFLECT_FIELD int32_t slots = 4;
 *   };
 */
#define BE_REFLECTED_EQUALITY(ClassName)                                                                                                                                                               \
    friend bool operator==(const ClassName& left, const ClassName& right) {                                                                                                                            \
        return ::BECore::ReflectedEquals(left, right);                                                                                                                                                 \
    }

namespace BECore {

    /**
     * @brief Whether two reflected objects are of one type and save the same: the canonical streams (CanonicalSerializer) of what `Serialize` writes
     *
     * False, with an assert, for an empty handle. What counts as equal: `Reflection/Diff/CLAUDE.md`.
     */
    [[nodiscard]] bool ReflectedEquals(const TypedRef& left, const TypedRef& right);

    /// The 64-bit hash of the same stream, equal for equal objects on every platform and build, so it may be stored. 0, with an assert, for an empty handle
    [[nodiscard]] uint64_t ReflectedHash(const TypedRef& object);

    /// The dynamic types of the two are compared; a type that is not registered is an empty handle
    template <typename T>
    requires Detail::HasStaticTypeMeta<T> [[nodiscard]] bool ReflectedEquals(const T& left, const T& right) {
        return ReflectedEquals(TypedRef::Of(left), TypedRef::Of(right));
    }

    template <typename T>
    requires Detail::HasStaticTypeMeta<T> [[nodiscard]] uint64_t ReflectedHash(const T& object) {
        return ReflectedHash(TypedRef::Of(object));
    }

}  // namespace BECore
