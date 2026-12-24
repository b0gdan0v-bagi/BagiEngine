#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Portrait is a canvas at least as tall as it is wide (a square is portrait, like CSS), landscape is wider than tall
    CORE_ENUM(UIOrientation, uint8_t, Any, Portrait, Landscape)

    /**
     * @brief A condition on the bounds of a canvas in UI units and on the named states of an element. Every part that is set must hold.
     *
     * A limit of 0 is not set. The aspect is width / height; the ranges include their ends. The states are asked per overridden element (UIVariants).
     */
    struct UIVariantCondition {
        UIOrientation orientation = UIOrientation::Any;
        float minAspect = 0.0f;
        float maxAspect = 0.0f;
        float minWidth = 0.0f;
        float maxWidth = 0.0f;
        float minHeight = 0.0f;
        float maxHeight = 0.0f;
        Vector<PoolString> states;  ///< each one must be on for the element or for an ancestor of it

        /// The most `state` parts FromText() takes: the text comes from a file
        static constexpr size_t kMaxStates = 8;

        /// The bounds part alone: the states are not looked at
        [[nodiscard]] bool Matches(const Rect& bounds) const;

        /// The set parts as "name:value" separated by ';' (`orientation:portrait;minAspect:1.5;state:hinted`), in the order of the fields, a `state` part per state; empty when nothing is set
        [[nodiscard]] String ToText() const;

        /// Reads the form of ToText(); the names and `portrait` / `landscape` / `any` are case-insensitive, the name of a state is not. The error names the part that was not understood
        [[nodiscard]] static std::expected<UIVariantCondition, String> FromText(StringView text);

        [[nodiscard]] bool operator==(const UIVariantCondition&) const = default;
    };

}  // namespace BECore
