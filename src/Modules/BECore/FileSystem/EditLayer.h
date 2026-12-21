#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>

namespace BECore {

    /// The flag that names the folder of FileSystem::SetContentOverlay(): `--content-overlay=<dir>`
    inline constexpr StringView kContentOverlayFlag = "--content-overlay";

    /// The argument that makes the program use @p directory as the content overlay; the text is the one CommandLine::FindValue(kContentOverlayFlag) reads back
    [[nodiscard]] String MakeContentOverlayArgument(const Path& directory);

    /**
     * @brief Whether the edits made in the editor outlive the run.
     *
     * NotApplicable: neither a browser build nor a folder layer, so there is no edit layer (a desktop editor writes into the project or into
     * --content-overlay). Persistent: the page's edit layer folder is kept in the site's IndexedDB (web/edits.js), or a folder layer is set. NotRemembered: a browser build whose edits
     * are gone at the next reload (IndexedDB refused or did not answer, the page could not be named, or the page has no web/edits.js).
     */
    CORE_ENUM(EditLayerState, uint8_t, NotApplicable, Persistent, NotRemembered)

    /// How far "Discard my edits" is: Running while the page empties the layer and writes that to IndexedDB, Failed with a reason when it could not (the folder is then already empty in this page, see
    /// web/CLAUDE.md, "`edits.js`")
    CORE_ENUM(EditLayerDiscardState, uint8_t, Idle, Running, Failed)

    /**
     * @brief The page's edit layer folder (Module.bagiEdits.directory of web/edits.js), the content overlay of an editor page.
     *
     * Empty off the web and when the page has no such script or the folder does not exist yet. Read before the application starts: the
     * page makes the folder before main(). Main thread only.
     */
    [[nodiscard]] Path WebEditLayerDirectory();

    /**
     * @brief The page's folder for the editor's own files (Module.bagiEdits.editorDirectory), inside the edit layer folder and kept as it is.
     *
     * Empty off the web, on a page without the script and while there is no folder. The page does not make the folder: whoever writes
     * into it does. Main thread only.
     */
    [[nodiscard]] Path WebEditorFilesDirectory();

    /// For tests: replace what WebEditorFilesDirectory() reads. An empty function restores the default.
    void SetWebEditorFilesDirectoryHandler(MoveOnlyFunction<Path()> handler);

    /**
     * @brief Gives a build with no page (a phone's app) its edit layer: @p directory is the content overlay the editor writes into, and
     * @p buildStamp names the content the program came with.
     *
     * The state, the base and the discard below then answer for this folder. The build the edits were made on is recorded in it, so an
     * update of the app can say the edits are older. An empty directory takes the layer away (tests). Main thread only.
     */
    void SetFolderEditLayer(const Path& directory, StringView buildStamp);

    /// Whether the editor's edits are kept; see EditLayerState. Main thread only
    [[nodiscard]] EditLayerState GetEditLayerState();

    /**
     * @brief Ask the page to discard the layer: it empties the folder, flushes it and reloads the page, but only after a flush that worked.
     *
     * The answer comes through ReadEditLayerDiscardState(), which reads Running at once when the page took the request. A folder layer
     * removes its `config/` and `assets/` before the call returns and restarts nothing: the program that has the old files loaded quits. Main thread only.
     */
    void RequestEditLayerDiscard();

    /// The state of the last RequestEditLayerDiscard(). One call into the page, no allocation; Idle with neither a page nor a folder layer. A page without the script reads Failed
    [[nodiscard]] EditLayerDiscardState ReadEditLayerDiscardState();

    /// Why the discard failed (Module.bagiEdits.discardError); empty when it did not
    [[nodiscard]] String ReadEditLayerDiscardError();

    /// For tests: replace what RequestEditLayerDiscard() calls. An empty function restores the default.
    void SetEditLayerDiscardHandler(MoveOnlyFunction<void()> handler);

    /// What the page said about an export: @p message is one line, for a toast and the log (what was exported, or why nothing was)
    struct EditLayerExportResult {
        bool ok = false;
        String message;
    };

    /**
     * @brief Ask the page to write the files of the layer as an edits package (tools/webedit/CLAUDE.md) and download it.
     *
     * The page does it before the call returns (Module.bagiEdits.exportChanges), so the result is final. Only saved files are in the
     * package, and no deleted one. Off the web, and on a page without the script, ok is false with the reason. Main thread only.
     */
    [[nodiscard]] EditLayerExportResult ExportEditLayer();

    /// For tests: replace what ExportEditLayer() asks; the handler gets the content version the page would. An empty function restores the default.
    void SetEditLayerExportHandler(MoveOnlyFunction<EditLayerExportResult(uint32_t)> handler);

    /**
     * @brief Tell the page which content version this build has (Module.bagiEdits.noteContentVersion(kContentVersion)).
     *
     * The page records the build its layer's edits were made on and needs the version for that; call it once before the first ReadEditLayerBase(),
     * after the layer's folder is loaded. A page without the script does nothing, and off the web it is a no-op. Main thread only.
     */
    void ReportEditLayerContentVersion();

    /**
     * @brief How the build the kept edits were made on compares with this page's build.
     *
     * None: no record (an empty layer, or the page cannot tell yet). Same: the same commits and content version. Changed: another build.
     * Unknown: files in the layer with no valid record, or a record and a page that cannot be compared. A folder layer writes the record when
     * it is read with no edits in the layer, and keeps it while there are some.
     */
    CORE_ENUM(EditLayerBaseState, uint8_t, None, Same, Changed, Unknown)

    /// The page's answer about the recorded build: @p text is the one line that names both builds, empty for None
    struct EditLayerBase {
        EditLayerBaseState state = EditLayerBaseState::None;
        String text;
    };

    /// Module.bagiEdits.baseState and baseText, read once, or what a folder layer's record says. None with an empty text with neither and on a page without the script. Main thread only
    [[nodiscard]] EditLayerBase ReadEditLayerBase();

    /// For tests: replace what ReadEditLayerBase() reads. An empty function restores the default.
    void SetEditLayerBaseHandler(MoveOnlyFunction<EditLayerBase()> handler);

}  // namespace BECore
