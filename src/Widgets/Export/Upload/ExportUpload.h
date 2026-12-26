#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/Export/ExportLaunch.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The program that sends export folders to the person's own builds; its command line and output: `Upload/CLAUDE.md`
    inline constexpr StringView kExportUploadProgram = "bagi-ci";

    /// The program on this computer, or nothing. Looked for at the first call and kept for the run of the editor
    [[nodiscard]] const Optional<String>& GetExportUploadTool();

    /// Says what `GetExportUploadTool` answers, for a test: the program's path, or an empty one for a computer without it; nothing (the default) has it looked for
    void SetExportUploadTool(Optional<String> tool);

    /// The arguments of one `put` of the export folders @p folders; an empty @p name or @p engineVersion leaves the tool its own
    [[nodiscard]] Vector<String> BuildExportUploadLaunch(StringView tool, StringView name, StringView engineVersion, Span<const String> folders);

    CORE_ENUM(ExportUploadStatus, uint8_t, Sent, Already, Failed)

    struct ExportUploadBuild {
        ExportUploadStatus status = ExportUploadStatus::Failed;
        String error;
    };

    /// The line of JSON a `put` ends with
    struct ExportUploadReport {
        bool ok = false;
        String error;
        /// In the order of the folders; may be shorter than they are
        Vector<ExportUploadBuild> builds;
        /// The page that lists the builds; empty without one
        String page;
    };

    /// An error for a text that is no report: a wrong shape is refused whole, so nothing is called sent on a guess
    [[nodiscard]] std::expected<ExportUploadReport, String> ParseExportUploadReport(StringView line);

    /// How far the whole send is, 0 to 1, by a line `[k/n] <file> <percent>%`; nothing for another line
    [[nodiscard]] Optional<float> ParseExportUploadProgress(StringView line);

    /**
     * @brief Runs @p arguments as a send: every line of both outputs but the report goes to the file @p log, which is replaced, as `Poll` takes it
     *
     * `GetReport` gives the report line once it came. A cancel asks the program to end, and it is killed after @p killGraceMs; destroying a running
     * send ends it and waits for that.
     */
    [[nodiscard]] std::expected<UniquePtr<IExportProcess>, String> StartExportUpload(Span<const String> arguments, StringView log, uint32_t killGraceMs);

}  // namespace BECore
