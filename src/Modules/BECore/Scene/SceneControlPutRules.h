#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class IComponent;

    /// The `bad_snapshot` of the part of a snapshot at @p path (empty for the snapshot itself)
    [[nodiscard]] ControlError MakeSnapshotError(StringView path, StringView reason);

    /// The refusal of a load of the entry at @p path: `interning` when a name was refused, else `bad_snapshot`. @p shown is the finding to tell, null when none was recorded
    [[nodiscard]] ControlError MakeLoadError(StringView path, const DeserializeError* shown, bool refusedName);

    /**
     * @brief The refusal of a change of @p field from what @p from holds to what @p to holds, when the field is a `readonly` or `hidden` one or a value below it that is changes
     *
     * @param path Names the object of the field in the snapshot, for the message
     */
    [[nodiscard]] std::expected<void, ControlError> RequireWritable(const FieldDesc& field, const TypedRef& from, const TypedRef& to, StringView path);

    /// RequireMayDisable() of a component of a put, whose entry is at @p path
    [[nodiscard]] std::expected<void, ControlError> RequireMayDisableInPut(const IComponent& component, bool wasEnabled, bool enabled, StringView path);

}  // namespace BECore
