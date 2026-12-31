#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Values/Sheet/SheetReport.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class FileSystem;
    class SheetLibrary;

    namespace SheetExportLimits {
        /// Where a project keeps its report templates and filled reports; no other file is read or written
        inline constexpr StringView kFolder = "assets/reports/";
        inline constexpr size_t kMaxPathBytes = 256;
        inline constexpr size_t kMaxTemplateBytes = 256 * 1024;
    }  // namespace SheetExportLimits

    CORE_ENUM(SheetExportFailure, uint8_t, InvalidParams, UnknownSheet, Report, Write)

    struct SheetExportError {
        SheetExportFailure failure = SheetExportFailure::InvalidParams;
        String message;
    };

    /// The format the extension of a report path picks, or why the path is no report file
    [[nodiscard]] std::expected<SheetReportFormat, String> CheckSheetExportPath(StringView path);

    /**
     * @brief The sheet @p sheet as a LaTeX document, written to @p out too when one is given
     *
     * @p written gets every file path written, also when the call fails after a write. Main thread.
     */
    [[nodiscard]] std::expected<String, SheetExportError> ExportSheetLatex(const FileSystem& files, const SheetLibrary& sheets, StringView sheet, Optional<StringView> out, Vector<String>& written);

    /**
     * @brief The template at @p templatePath filled from the sheets, written to @p out too when one is given; @p text, when given, is saved as the template first
     *
     * A fill with a problem writes no @p out. @p written and the thread are those of `ExportSheetLatex`.
     */
    [[nodiscard]] std::expected<String, SheetExportError> FillSheetReportFile(const FileSystem& files, const SheetLibrary& sheets, StringView templatePath, Optional<StringView> text,
                                                                              Optional<StringView> out, Vector<String>& written);

}  // namespace BECore
