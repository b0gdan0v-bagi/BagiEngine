#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <expected>

namespace BECore {

    /// What the methods that read and write a field by name share: the `value` on the wire, the write rules of a client and the codes of a refused access

    namespace ControlErrors {
        /// What is addressed takes no edit; the message says why
        inline constexpr StringView kNotEditable = "not_editable";
    }  // namespace ControlErrors

    /// The member `value` of @p params as the value of a field: a boolean, an integer (`int64_t`, or `uint64_t` above its range; past 64 bits it is a number),
    /// a finite number or a string; `invalid_params` for an absent or any other value
    [[nodiscard]] std::expected<PropertyValue, ControlError> ReadPropertyValue(JsonView params);

    /// @p value as the writer writes it: the bare scalar
    void WritePropertyValue(JsonWriter& writer, const PropertyValue& value);

    /// `SetProperty` as a client writes content: a name field (`PoolString`) takes only a text the pool already holds, else `interning`, so that a client
    /// cannot grow the pool
    [[nodiscard]] std::expected<void, PropertyError> SetClientProperty(TypedRef root, const PropertyPath& path, const PropertyValue& value);

    /// The wire code of a refused access. A path over a limit is an invalid path to a client
    [[nodiscard]] ControlError MakePropertyControlError(const PropertyError& error);

}  // namespace BECore
