#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Reflection/FieldAttributes.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Types/Types.h>
#include <cmath>
#include <cstdint>
#include <expected>
#include <limits>
#include <type_traits>
#include <utility>

namespace BECore {

    /**
     * @brief Why a value does not go into a bool or a number
     *
     * The reason names no path and no argument: the caller puts what it writes to in front. Every writer by name takes its rules from
     * the functions here, so a value one of them refuses is refused by all.
     */
    struct LeafRefusal {
        PropertyErrorCode code = PropertyErrorCode::type_mismatch;
        String reason;
    };

    /// What @p value is, in a message
    [[nodiscard]] inline StringView PropertyValueKindName(const PropertyValue& value) {
        if (std::holds_alternative<bool>(value)) {
            return "a bool";
        }
        if (std::holds_alternative<int64_t>(value) || std::holds_alternative<uint64_t>(value)) {
            return "an integer";
        }
        if (std::holds_alternative<double>(value)) {
            return "a number";
        }
        return "a string";
    }

    /// The refusal of a value of the wrong kind: `the <subject> takes <expected>, got <what it is>`
    [[nodiscard]] inline LeafRefusal LeafMismatch(StringView subject, StringView expected, const PropertyValue& value) {
        return {PropertyErrorCode::type_mismatch, Format("the {} takes {}, got {}", subject, expected, PropertyValueKindName(value))};
    }

    /**
     * @brief @p value as a `T`, a bool or a number; never wrapped, never rounded to an integer
     *
     * A bool takes a `bool`. An integer takes an `int64_t` or a `uint64_t` that fits (a `double` is a mismatch even when whole). A
     * floating type takes any number kind, but a finite one within what `T` holds. @p subject is what takes the value, for the reason.
     */
    template <typename T>
    requires std::is_arithmetic_v<T> [[nodiscard]] std::expected<T, LeafRefusal> ConvertLeaf(const PropertyValue& value, StringView subject = "field") {
        if constexpr (std::is_same_v<T, bool>) {
            if (const bool* given = std::get_if<bool>(&value)) {
                return *given;
            }
            return std::unexpected(LeafMismatch(subject, "a bool", value));
        } else if constexpr (std::is_integral_v<T>) {
            if (const int64_t* signedValue = std::get_if<int64_t>(&value)) {
                if (!std::in_range<T>(*signedValue)) {
                    return std::unexpected(LeafRefusal{PropertyErrorCode::out_of_range, Format("{} does not fit the {}", *signedValue, subject)});
                }
                return static_cast<T>(*signedValue);
            }
            if (const uint64_t* unsignedValue = std::get_if<uint64_t>(&value)) {
                if (!std::in_range<T>(*unsignedValue)) {
                    return std::unexpected(LeafRefusal{PropertyErrorCode::out_of_range, Format("{} does not fit the {}", *unsignedValue, subject)});
                }
                return static_cast<T>(*unsignedValue);
            }
            return std::unexpected(LeafMismatch(subject, "an integer", value));
        } else {
            double wide = 0.0;
            if (const double* number = std::get_if<double>(&value)) {
                wide = *number;
            } else if (const int64_t* signedValue = std::get_if<int64_t>(&value)) {
                wide = static_cast<double>(*signedValue);
            } else if (const uint64_t* unsignedValue = std::get_if<uint64_t>(&value)) {
                wide = static_cast<double>(*unsignedValue);
            } else {
                return std::unexpected(LeafMismatch(subject, "a number", value));
            }
            if (!std::isfinite(wide)) {
                return std::unexpected(LeafRefusal{PropertyErrorCode::out_of_range, "the number is not finite"});
            }
            if (std::fabs(wide) > static_cast<double>(std::numeric_limits<T>::max())) {
                return std::unexpected(LeafRefusal{PropertyErrorCode::out_of_range, Format("{} is beyond what the {} holds", wide, subject)});
            }
            return static_cast<T>(wide);
        }
    }

    /// The `range` of a field, both bounds inside; a field without one takes every number
    [[nodiscard]] inline std::expected<void, LeafRefusal> CheckLeafRange(const FieldAttributes& attributes, double value) {
        if (attributes.hasRange && !(value >= attributes.rangeMin && value <= attributes.rangeMax)) {
            return std::unexpected(LeafRefusal{PropertyErrorCode::out_of_range, Format("{} is outside the range {}..{}", value, attributes.rangeMin, attributes.rangeMax)});
        }
        return {};
    }

}  // namespace BECore
