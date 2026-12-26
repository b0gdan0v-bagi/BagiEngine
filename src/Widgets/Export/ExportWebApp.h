#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    // The web app manifest and the icons of a project's page: `read_app_file` and `write_web_app` of `tools/web/package.py` do the same for
    // the script, so the two change together; `tools/export/tests/web_page_cases.json` holds both to the same output

    /// One entry of `icons` of the project's `web/app.json`
    struct ExportWebIcon {
        /// Canonical
        Path source;
        /// The file name the page gets it under
        String name;
        String sizes;
        Optional<String> purpose;
        uint64_t area = 0;
    };

    /// The settings of the web app manifest, defaults filled in
    struct ExportWebApp {
        String name;
        String shortName;
        String orientation;
        String backgroundColor;
        String themeColor;
        /// Empty when the file lists none: the page then gets flat icons of the theme colour
        Vector<ExportWebIcon> icons;
    };

    /**
     * @brief The `web/app.json` of the project at @p project over the defaults, @p defaultName for a file that names none; reads only.
     *
     * A missing file is all defaults. An error sentence for a file or an icon it names that the page cannot take.
     */
    [[nodiscard]] std::expected<ExportWebApp, String> ReadExportWebApp(const Path& project, StringView defaultName);

    /// Writes `manifest.webmanifest` and `icons/` (emptied first) into @p page. The names of the files written, below @p page
    [[nodiscard]] std::expected<Vector<String>, String> WriteExportWebApp(const ExportWebApp& app, const Path& page);

}  // namespace BECore
