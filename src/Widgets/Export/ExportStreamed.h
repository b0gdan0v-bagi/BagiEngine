#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    // The `streamed/` folders of a project's web page: `tools/web/streamed_split.py`, as `tools/export/web_project.py` runs it on a project,
    // does the same for the script, so the two change together; `tools/export/tests/web_page_cases.json` holds both to the same output

    /// The virtual root of a project's pack, `BE_WEB_PROJECT_ROOT` of `cmake/BagiWeb.cmake`
    inline constexpr StringView kExportPackRoot = "/bagi/project";

    /// A top-level folder of this name in `config/` or `assets/` is published beside the page and not packed
    inline constexpr StringView kExportStreamedName = "streamed";

    /// A page compiles no shader, so no source is packed or published
    inline constexpr StringView kExportShaderSources[] = {".slang", ".slangh"};

    /// Where the published files lie below the page's folder: `<page>/streamed/project/<path>`
    inline constexpr StringView kExportStreamedFolder = "streamed/project";

    /// One file of the project's `config/streamed/` or `assets/streamed/`
    struct ExportStreamedFile {
        /// Below the project and below the root of its pack: `assets/streamed/a.png`
        String path;
        uint64_t size = 0;
    };

    struct ExportStreamed {
        /// Sorted by path, byte by byte
        Vector<ExportStreamedFile> files;
        /// The text of the `index.xml` of those files; empty without files, and the pack then has none
        String index;
    };

    /**
     * @brief What the page of the project at @p project publishes beside itself; reads only.
     *
     * An error sentence, with the project's own file names, when the scene config or a node file it nests names a streamed file: the page
     * would load the scene without it.
     */
    [[nodiscard]] std::expected<ExportStreamed, String> ReadExportStreamed(const Path& project);

}  // namespace BECore
