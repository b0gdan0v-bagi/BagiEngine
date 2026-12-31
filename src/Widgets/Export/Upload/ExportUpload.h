#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Artifacts/BagiCi.h>
#include <Widgets/Export/ExportLaunch.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The arguments of one `put` of the export folders @p folders; an empty @p name or @p engineVersion leaves the tool its own
    [[nodiscard]] Vector<String> BuildExportUploadLaunch(StringView tool, StringView name, StringView engineVersion, Span<const String> folders);

    /// An upload is a `put` like any other, and so is its report
    using ExportUploadStatus = BagiCiPutStatus;
    using ExportUploadBuild = BagiCiPutRow;
    using ExportUploadReport = BagiCiPutReport;

    /// ParseBagiCiPutReport with the upload's own sentence for a text that is no report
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
