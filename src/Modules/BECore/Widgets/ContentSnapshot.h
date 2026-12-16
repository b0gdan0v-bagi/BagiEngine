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

    /**
     * @brief A copy of the JSON text @p whole with the value at @p path replaced by @p raw, one JSON value; the rest of the text is kept as it is
     *
     * The path follows the members of objects and the elements of arrays. A last name the object does not hold is added to it (a field that is left
     * out of a snapshot: an empty `Optional`), so a reader decides whether the object takes it; an empty path gives @p raw. `not_found` for a member
     * above the last that is not there, `out_of_range` for an index past the array, `invalid_path` for a step the value cannot take (a name on an
     * array, an index on an object, a map key), `invalid_params` for a @p raw or a @p whole that is no JSON.
     */
    [[nodiscard]] std::expected<String, ControlError> ReplaceAtPath(StringView whole, const PropertyPath& path, StringView raw);

}  // namespace BECore
