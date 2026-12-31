#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class ControlService;
    class SheetLibrary;

    /// The error codes of `sheet_read` that no other method has; they are part of the protocol
    namespace SheetControlErrors {
        /// The project has no sheet of that name
        inline constexpr StringView kUnknownSheet = "unknown_sheet";
    }  // namespace SheetControlErrors

    /**
     * @brief Registers `sheet_read {sheet?}`: the sheets of the project, or one of them with every row or every error
     *
     * The answers are `Sheet/CLAUDE.md`, "Reading over the control API". Reads `CoreManager::GetSheets()`, or @p sheets when given, which
     * outlives the service. Called by `RegisterControlBuiltins`.
     */
    void RegisterSheetControl(ControlService& service, const SheetLibrary* sheets = nullptr);

}  // namespace BECore
