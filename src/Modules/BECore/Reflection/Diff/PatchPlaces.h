#pragma once

#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Types/Types.h>

/// How a path of a patch finds its way through an object: shared by the code that makes a patch and the code that applies one
namespace BECore::PatchPlaces {

    /// The names of the two members of a pair in a path and in a file
    inline constexpr StringView kPairKeys[] = {"first", "second"};

    /// The segment of a field, a pair member or the active alternative of a variant
    [[nodiscard]] PathSegment NameSegment(StringView name);

    [[nodiscard]] PathSegment IndexSegment(size_t index);

    [[nodiscard]] String PathText(const PropertyPath& path);

    /// The field a path means by @p name: the nearest declaration in the chain of @p type; its `field` is null when there is none
    [[nodiscard]] FieldRef FindField(const TypeInfo& type, StringView name);

    /// The address of @p field in @p object, an object of the type the field was found from
    [[nodiscard]] void* FieldValue(const TypedRef& object, const FieldRef& field);

    /// The object the pointer at @p pointer points to, as its dynamic type; empty for a null pointer and a pointee that is no registered `BE_CLASS`
    [[nodiscard]] TypedRef Pointee(const ValueAccess& access, void* pointer);

    /// The value of an `Object` as a handle of its class; empty when that is not registered
    [[nodiscard]] TypedRef ObjectValue(const ValueAccess& access, void* value);

}  // namespace BECore::PatchPlaces
