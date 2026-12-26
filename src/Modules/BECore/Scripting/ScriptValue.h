#pragma once

#include <BECore/Reflection/MathTypes.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/NodeId.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/EventsByName.h>
#include <cstdint>
#include <type_traits>
#include <variant>

namespace BECore {

    /// A reference of a script to an object of a script host. It holds no address; generation 0 names no object
    struct ScriptHandle {
        uint32_t slot = 0;
        uint32_t generation = 0;

        [[nodiscard]] constexpr bool operator==(const ScriptHandle&) const = default;

        [[nodiscard]] constexpr explicit operator bool() const {
            return generation != 0;
        }
    };

    /// A UI colour (`UIColor`) as it crosses whole
    struct ScriptColor {
        /// Of a token: the current theme's on a read, ignored on a write
        Color color;
        /// The name of the theme token without the `@`; empty: a literal colour
        StringView token;
    };

    /// A table of the binding that stands for a struct or a list: `IScriptValues` of the call reads it, and it names nothing outside that call
    struct ScriptTable {
        uint32_t id = 0;

        [[nodiscard]] constexpr bool operator==(const ScriptTable&) const = default;
    };

    /**
     * @brief A value that crosses the boundary of a script host; `monostate` is no value
     *
     * A `StringView` that a host gives views the object's own text or a buffer of the host: it is valid until the next call of the host.
     * A new alternative goes at the end: the script fuzz seeds hold the index of each.
     */
    using ScriptValue =
        Variant<std::monostate, bool, int64_t, uint64_t, double, StringView, Vec2, Vec3, Vec4, IVec2, Quat, Rect, Color, ScriptHandle, Vec2d, Vec3d, Vec4d, Quatd, ScriptColor, NodeId, ScriptTable>;

    /// Why a script host refused: the names of `PropertyErrorCode` and `CallStatus` as they are, then the host's own
    CORE_ENUM(ScriptStatus, uint8_t, invalid_path, too_long, not_found, not_a_value, type_mismatch, out_of_range, read_only, hidden, interning, no_visitor, not_fixed, not_a_list, unknown_type,
              component_exists, unknown_method, not_callable, const_object, bad_arguments, stale_handle, unknown_root, no_object, unsupported_type, too_many_paths, unknown_event, not_dispatchable,
              limit_exceeded, script_error)

    /// The status of the same name as a code of the library
    [[nodiscard]] inline ScriptStatus ScriptStatusOf(PropertyErrorCode code) {
        return EnumUtils<ScriptStatus>::FromString(EnumUtils<PropertyErrorCode>::ToString(code));
    }

    [[nodiscard]] inline ScriptStatus ScriptStatusOf(CallStatus status) {
        return EnumUtils<ScriptStatus>::FromString(EnumUtils<CallStatus>::ToString(status));
    }

    /// Of a refused subscription; a status only an emit gives has no `ScriptStatus`
    [[nodiscard]] inline ScriptStatus ScriptStatusOf(EventByNameStatus status) {
        return EnumUtils<ScriptStatus>::FromString(EnumUtils<EventByNameStatus>::ToString(status));
    }

    struct ScriptError {
        ScriptStatus code = ScriptStatus::not_found;
        String message;
    };

    /// A property of a type, resolved once by `IScriptHost::ResolveProperty`; it means nothing to another host
    struct ScriptPropertyId {
        uint32_t index = 0;

        [[nodiscard]] constexpr bool operator==(const ScriptPropertyId&) const = default;
    };

    /// Calls @p visitor with the math value that the `ScriptValue` @p value holds; false when it holds none
    template <typename TValue, typename TVisitor>
    bool VisitMathValue(TValue& value, TVisitor&& visitor) {
        return std::visit(
            [&visitor](auto& held) {
                if constexpr (MathValue<std::remove_cvref_t<decltype(held)>>) {
                    visitor(held);
                    return true;
                } else {
                    return false;
                }
            },
            value);
    }

    /// Which math type @p value holds, or none
    [[nodiscard]] inline Optional<MathType> MathTypeOfValue(const ScriptValue& value) {
        Optional<MathType> type;
        VisitMathValue(value, [&type](const auto& held) { type = MathTypeOf(DescribeType<std::remove_cvref_t<decltype(held)>>()); });
        return type;
    }

    /// The value a write or a conversion by name takes (a text is copied); empty for `monostate`, a math value, a handle, a node and a table
    [[nodiscard]] inline Optional<PropertyValue> ToPropertyValue(const ScriptValue& value) {
        if (const bool* flag = std::get_if<bool>(&value)) {
            return PropertyValue(std::in_place_type<bool>, *flag);
        }
        if (const int64_t* signedValue = std::get_if<int64_t>(&value)) {
            return PropertyValue(std::in_place_type<int64_t>, *signedValue);
        }
        if (const uint64_t* unsignedValue = std::get_if<uint64_t>(&value)) {
            return PropertyValue(std::in_place_type<uint64_t>, *unsignedValue);
        }
        if (const double* number = std::get_if<double>(&value)) {
            return PropertyValue(std::in_place_type<double>, *number);
        }
        if (const StringView* text = std::get_if<StringView>(&value)) {
            return PropertyValue(std::in_place_type<String>, String(text->data(), text->size()));
        }
        return std::nullopt;
    }

}  // namespace BECore
