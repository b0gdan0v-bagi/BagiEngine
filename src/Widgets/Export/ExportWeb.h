#pragma once

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/Export/ExportApp.h>
#include <Widgets/Export/ExportOutput.h>
#include <Widgets/Export/ExportProject.h>
#include <Widgets/Export/ExportStreamed.h>
#include <Widgets/Export/ExportWebApp.h>
#include <atomic>
#include <expected>

namespace BECore {

    // The web page of a project folder as a downloaded editor makes it, from the ready player its package carries. `tools/export/web_project.py`
    // fills the same page for the script, so the two change together; the pack is read by `web/project_pack.js`

    /// The folder `web-player/` of the package's folder @p package when it holds all of the ready player, nothing otherwise
    [[nodiscard]] Optional<Path> FindExportWebPlayer(const Path& package);

    /// What a page was found to need before anything is written
    struct ExportWebPlan {
        ExportProject project;
        ExportWebApp app;
        ExportStreamed streamed;
        /// `page/` of the package's player
        Path page;
        /// The text of the player's manifest.json
        String pageManifest;
        /// The text of the project's index.html: the player's, with the page's name as its title
        String index;
        /// The project's application config with the player's renderers; nothing for a project without one, whose page then runs the player's
        Optional<String> applicationConfig;
        /// Canonical; the page replaces this folder as a whole
        Path output;
    };

    /**
     * @brief Everything that can be refused: the project, its `web/app.json`, a scene that names a streamed file, the package's player and the
     * output folder, by default `<project>/dist/<Name>-web-release`. Writes nothing. Main thread: it reads XML.
     */
    [[nodiscard]] std::expected<ExportWebPlan, String> PlanExportWeb(const ExportAppRequest& request);

    /**
     * @brief Makes the page and its zip into the plan's output folder, with the lines of the export script in @p log
     *
     * A failure or a cancel leaves the page that was there. Reads and writes files and runs `chmod` and `ditto`, so any thread may call it; it
     * blocks until it ends. @p cancel is looked at between two files or pieces of a large one.
     *
     * @return the script's exit code: 0, 1 or `kExportExitCancelled`
     */
    [[nodiscard]] int RunExportWeb(const ExportWebPlan& plan, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel);

}  // namespace BECore
