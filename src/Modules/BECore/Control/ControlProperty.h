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

    /// @p value as the value of a field when it is a boolean, an integer, a finite number or a string; empty for any other kind
    [[nodiscard]] Optional<PropertyValue> ScalarPropertyValue(JsonView value);

    /// @p value as the writer writes it: the bare scalar
    void WritePropertyValue(JsonWriter& writer, const PropertyValue& value);

    /// Whether the UTF-8 @p text holds a control character (below 0x20, 0x7F, or U+0080 to U+009F), which a name or a label a client brings must not:
    /// an XML file does not give all of them back, and a terminal acts on them
    [[nodiscard]] bool HasControlCharacter(StringView text);

    /**
     * @brief `SetProperty` as a client writes content: the one rule for the names a client brings
     *
     * A name field (`PoolString`) takes a text the pool already holds. A new one goes into the pool, which never frees, only while @p authoring (new
     * content needs names no file had yet), up to `ReaderLimits::kMaxPoolStringBytes` (a longer one would not load back) and with no control character;
     * else `interning`, whose message says why. A `String` field takes any text. No field takes a text with a NUL byte (`out_of_range`): XML, the
     * form content is saved in, would cut it there.
     */
    [[nodiscard]] std::expected<void, PropertyError> SetClientProperty(TypedRef root, StringView path, const PropertyValue& value, bool authoring);
    [[nodiscard]] std::expected<void, PropertyError> SetClientProperty(TypedRef root, const PropertyPath& path, const PropertyValue& value, bool authoring);

    /// The wire code of a refused access. A path over a limit is an invalid path to a client
    [[nodiscard]] ControlError MakePropertyControlError(const PropertyError& error);

    /// The refusal of an access with @p code, to return from a handler or a reader; its wire code is MakePropertyControlError()'s
    [[nodiscard]] std::unexpected<ControlError> RefuseProperty(PropertyErrorCode code, String message);

}  // namespace BECore
