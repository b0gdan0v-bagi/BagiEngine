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
        inline constexpr StringView kLatexExtension = ".tex";
        inline constexpr StringView kMarkdownExtension = ".md";
        inline constexpr size_t kMaxPathBytes = 256;
        inline constexpr size_t kMaxTemplateBytes = 256 * 1024;
        /// A larger file is taken for no export, so none is written over it
        inline constexpr size_t kMaxExportBytes = 4 * 1024 * 1024;
    }  // namespace SheetExportLimits

    CORE_ENUM(SheetExportFailure, uint8_t, InvalidParams, UnknownSheet, Report, Write)

    struct SheetExportError {
        SheetExportFailure failure = SheetExportFailure::InvalidParams;
        String message;
    };

    /// The format the extension of a report path picks, or why the path is no report file
    [[nodiscard]] std::expected<SheetReportFormat, String> CheckSheetExportPath(StringView path);

    /**
     * @brief Whether the report file @p path is one an export wrote, which alone an export may replace
     *
     * Its last line is the mark of an export and it holds no placeholder. Main thread.
     */
    [[nodiscard]] bool IsSheetExport(const FileSystem& files, StringView path);

    /**
     * @brief The sheet @p sheet as a LaTeX document, written to @p out too when one is given
     *
     * A file at @p out that is no export (`IsSheetExport`) fails the call and stays. @p written gets every file path written, also when the call fails after
     * a write. Main thread.
     */
    [[nodiscard]] std::expected<String, SheetExportError> ExportSheetLatex(const FileSystem& files, const SheetLibrary& sheets, StringView sheet, Optional<StringView> out, Vector<String>& written);

    /**
     * @brief The template at @p templatePath filled from the sheets, written to @p out too when one is given; @p text, when given, is saved as the template first
     *
     * A fill with a problem writes no @p out. The rule for @p out, @p written and the thread are those of `ExportSheetLatex`.
     */
    [[nodiscard]] std::expected<String, SheetExportError> FillSheetReportFile(const FileSystem& files, const SheetLibrary& sheets, StringView templatePath, Optional<StringView> text,
                                                                              Optional<StringView> out, Vector<String>& written);

}  // namespace BECore
