#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /**
     * @brief Writes what @p path names inside one object as one JSON value: the part of a `doc_snapshot` that is more than a leaf
     *
     * @p object is the object, of the type @p type, written as `JsonDeserializer` reads it. The path follows the fields of objects and the elements of
     * lists; whatever lies deeper in a map, a pair or a variant is `not_a_value`, whose message calls the path @p shownPath, and is read with the value
     * around it. Nothing is written on an error.
     */
    [[nodiscard]] std::expected<void, ControlError> WriteSnapshotPart(StringView object, const TypeInfo& type, const PropertyPath& path, StringView shownPath, JsonWriter& writer);

}  // namespace BECore
