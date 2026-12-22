#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <expected>

namespace BECore {

    struct SchemaAnswer;

    /// The most bytes of one guide text: a game's schema grows, and a model's program cuts a long answer in the middle of a line
    inline constexpr size_t kMaxScriptGuideBytes = 48 * 1024;

    /**
     * @brief The text of the control method `script_guide`: what a script sees of the API in @p schema
     *
     * With an empty @p type the index: the roots, the global events with their fields, the global `input` with the mapped @p actions and @p axes, the canvas
     * elements with their paths when the schema has a canvas, the components with their fields. With a @p type the LuaLS annotation of the type and then of its ancestors, the same bytes
     * `tools/schema/schema_to_luals.py` writes into its stubs. A text over `kMaxScriptGuideBytes` is cut at the end of a line and says so. A type the schema does not have is `unknown_type`.
     */
    [[nodiscard]] std::expected<String, ControlError> MakeScriptGuide(const SchemaAnswer& schema, StringView type, Span<const PoolString> actions = {}, Span<const PoolString> axes = {});

}  // namespace BECore
