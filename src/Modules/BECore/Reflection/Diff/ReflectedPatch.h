#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <type_traits>

namespace BECore {

    CORE_ENUM(PatchOpKind, uint8_t, Set, Insert, Remove)

    /// One change at one place of an object. The path and the value texts are a stored format: `Reflection/Diff/CLAUDE.md`
    struct ReflectedPatchOp {
        BE_CLASS(ReflectedPatchOp)

        BE_REFLECT_FIELD PatchOpKind kind = PatchOpKind::Set;
        /// The place in the syntax of `ParsePropertyPath`
        BE_REFLECT_FIELD String path;
        /// The value the place had; empty for an `Insert`
        BE_REFLECT_FIELD String before;
        /// The value the place gets; empty for a `Remove`
        BE_REFLECT_FIELD String after;
    };

    /// What turns one object of a type into another, as data: kept, sent and applied like any reflected object
    struct ReflectedPatch {
        BE_CLASS(ReflectedPatch)

        /// The name of the dynamic type of the objects the paths start at
        BE_REFLECT_FIELD String type;
        /// Applied in this order: a path is meant for the object as the ops before it left it
        BE_REFLECT_FIELD Vector<ReflectedPatchOp> ops;
    };

    CORE_ENUM(PatchErrorCode, uint8_t, NoObject, TypeMismatch, ConstObject, BadPath, NotFound, OutOfRange, KeyExists, Full, NotSupported, BadValue)

    struct PatchError {
        PatchErrorCode code = PatchErrorCode::NoObject;
        /// The index of the refused op; 0 for an error that is no op's
        size_t op = 0;
        String message;
    };

    /**
     * @brief The patch that turns @p from into @p to, two objects of one dynamic type; it names the deepest places that differ
     *
     * No op exactly when the two are `ReflectedEquals`, except for a field that is never read back (`TextView`), which no patch holds. An
     * error for two types, and for a difference that cannot be said: a text with a NUL byte, a value over the reader's limit, a value that
     * can only be set whole and cannot be replaced.
     */
    [[nodiscard]] std::expected<ReflectedPatch, PatchError> ReflectedDiff(const TypedRef& from, const TypedRef& to);

    /// The dynamic types of the two are taken; a type that is not registered is an empty handle
    template <typename T>
    requires Detail::HasStaticTypeMeta<T> [[nodiscard]] std::expected<ReflectedPatch, PatchError> ReflectedDiff(const T& from, const T& to) {
        return ReflectedDiff(TypedRef::Of(from), TypedRef::Of(to));
    }

    /**
     * @brief Applies the ops of @p patch to @p object in place; after a failure the object is as it was
     *
     * Refused for a const handle and for an object of another type than `patch.type`. The `before` of an op is not compared with the object. Runs
     * no hook and no lifecycle: what changed is said by the paths of the ops. Never asserts on a bad patch. The rest of the contract (what is read
     * and interned, whose patches are safe): `Reflection/Diff/CLAUDE.md`.
     */
    [[nodiscard]] std::expected<void, PatchError> ApplyPatch(const TypedRef& object, const ReflectedPatch& patch);

    template <typename T>
    requires Detail::HasStaticTypeMeta<std::remove_const_t<T>> [[nodiscard]] std::expected<void, PatchError> ApplyPatch(T& object, const ReflectedPatch& patch) {
        return ApplyPatch(TypedRef::Of(object), patch);
    }

    /// The patch that takes back what @p patch did: applied after it, to the object it left, it gives the object as it was before
    [[nodiscard]] ReflectedPatch InvertPatch(const ReflectedPatch& patch);

}  // namespace BECore
