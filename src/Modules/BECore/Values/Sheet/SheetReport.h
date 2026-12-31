#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    CORE_ENUM(SheetReportFormat, uint8_t, Latex, Markdown)

    namespace SheetReportLimits {
        /// A placeholder repeated over a template cannot grow the report without end
        inline constexpr size_t kMaxOutputBytes = 1024 * 1024;
        /// Problems past these are only counted
        inline constexpr size_t kMaxProblems = 20;
    }  // namespace SheetReportLimits

    /**
     * @brief @p text with every placeholder `{{Sheet.name}}` or `{{Sheet.name:form}}` replaced by what @p sheets hold, or every problem, each with its line
     *
     * The placeholders and their forms are `Sheet/CLAUDE.md`, "Reports". Any other text, braces included, stays as it is.
     */
    [[nodiscard]] std::expected<String, Vector<String>> FillSheetReport(StringView text, SheetReportFormat format, Span<const LoadedSheet> sheets);

    /// Whether @p text holds the shape of a placeholder, whatever it names: the sign of a template
    [[nodiscard]] bool HasSheetPlaceholder(StringView text);

}  // namespace BECore
