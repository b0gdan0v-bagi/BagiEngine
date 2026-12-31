#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class ControlService;
    class FileSystem;
    class SheetLibrary;

    /// The error codes of the sheet methods; they are part of the protocol
    namespace SheetControlErrors {
        /// The project has no sheet of that name
        inline constexpr StringView kUnknownSheet = "unknown_sheet";
        /// A sheet or a template cannot be written out; the message lists why
        inline constexpr StringView kReportFailed = "report_failed";
        /// The disk did not take a file
        inline constexpr StringView kWriteFailed = "write_failed";
    }  // namespace SheetControlErrors

    /**
     * @brief Registers `sheet_read {sheet?}`, the sheets of the project or one of them with every row or every error, and `sheet_export`, which writes a sheet as
     * LaTeX or fills a report template
     *
     * The answers are `Sheet/CLAUDE.md`, "Over the control API". Reads `CoreManager::GetSheets()` and the files of `CoreManager::GetFileSystem()`, or @p sheets
     * and @p files when given, which outlive the service. Called by `RegisterControlBuiltins`.
     */
    void RegisterSheetControl(ControlService& service, const SheetLibrary* sheets = nullptr, const FileSystem* files = nullptr);

}  // namespace BECore
